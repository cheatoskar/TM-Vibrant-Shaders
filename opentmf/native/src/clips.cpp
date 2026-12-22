// src/clips/clips.cpp for OpenTMF, without the recorder (OpenTMF's own).
#include "clips.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>

#include "files.h"         // replaceFile
#include "misc_internal.h" // openFile
#include "plugin_log.h"
#include "race.h"
#include "tmvs_model.h"

namespace tmvs {
namespace clips {
namespace {

Config* g_config = nullptr;
Bridge g_bridge;
Support g_support = Support::Missing;
State g_state;
Settings g_settings;
RunTracker g_tracker;
RunLog g_runs;
CheckpointTracker g_checkpoints;
Toast g_toast;

std::map<int, std::string> g_open; // saves under way: what each is, for the message
int g_nextSave = 1;

std::map<std::string, int> g_bests; // map UID -> ms (TMVS: TMClips/bests.ini)
bool g_bestsRead = false;

// The finish: OpenTMF lists its time at once and sends the event up to 30 frames later (race.cpp). The clip ends after
// the crossing, so the frame a new time came in counts.
size_t g_passed = 0;
double g_crossedAt = -1.0;
int g_checkpointTime = -1; // the last checkpoint event: times up to it are no finish
bool g_missed = false;     // the plugin was off: checkpoints passed before the next update count as confirmed

void showToast(const std::string& text, bool ok) {
    g_toast.text = text;
    g_toast.start = seconds();
    g_toast.ok = ok;
}

Settings readSettings() {
    Settings s;
    if (!g_config) return s;
    const auto on = [](const char* key, bool fallback) { return g_config->value(key, fallback ? 1.0f : 0.0f) != 0.0f; };
    const auto number = [](const char* key, float fallback, float lo, float hi) { return std::clamp(g_config->value(key, fallback), lo, hi); };
    s.enabled = on("Clips.Enabled", false);
    s.onFinish = static_cast<int>(number("Clips.SaveOnFinish", 1.0f, 0.0f, 2.0f));
    s.keySeconds = static_cast<int>(number("Clips.KeySeconds", 30.0f, 5.0f, 600.0f));
    s.before = number("Clips.Before", 3.0f, 0.0f, 30.0f);
    s.after = number("Clips.After", 3.0f, 0.0f, 30.0f);
    s.toast = on("Clips.SavedMessage", true);
    s.checkpointClips = on("Clips.CheckpointClips", false);
    return s;
}

// --- the best times ------------------------------------------------------------------------------------------------------
std::string bestsPath() { return g_config->folder() + "/clip-bests.ini"; }

void readBests() {
    if (g_bestsRead) return;
    g_bestsRead = true;
    g_bests.clear();
    std::FILE* f = misc::openFile(bestsPath(), "rb");
    if (!f) return;
    char line[256];
    while (std::fgets(line, sizeof(line), f)) {
        const std::string text = line;
        const size_t eq = text.rfind('=');
        const int ms = eq == std::string::npos ? 0 : std::atoi(text.c_str() + eq + 1);
        if (eq && ms > 0) g_bests[text.substr(0, eq)] = ms;
    }
    std::fclose(f);
}

int bestTime(const std::string& map) {
    readBests();
    const auto it = g_bests.find(map);
    return it == g_bests.end() ? -1 : it->second;
}

void setBestTime(const std::string& map, int ms) {
    if (map.empty()) return;
    readBests();
    g_bests[map] = ms;
    std::string out = "[Bests]\n";
    for (const auto& b : g_bests) out += b.first + "=" + std::to_string(b.second) + "\n";
    if (!replaceFile(bestsPath(), out)) pluginLog("clips: the best times could not be saved");
}

// --- saving --------------------------------------------------------------------------------------------------------------
std::string dateText() {
    const std::time_t now = std::time(nullptr);
    std::tm t = {};
#if defined(_WIN32)
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    char text[96];
    std::snprintf(text, sizeof(text), "%04d-%02d-%02d_%02d-%02d-%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
    return text;
}

// The buffer is there (TMVS: the recorder runs, also while the export or a photo pauses it).
bool recording() { return g_support == Support::Works && (g_state.status == State::Running || g_state.status == State::Paused); }

bool save(double from, double to, const std::string& map, const std::string& raceTime, const std::string& what) {
    const int id = g_nextSave++;
    g_open[id] = what; // before the call: the answer may come in it
    if (g_bridge.save && g_bridge.save(from, to, clipName(map, dateText(), raceTime), id)) return true;
    g_open.erase(id);
    pluginLog("clips: the save of %s was refused", what.c_str());
    showToast("Clip not saved", false);
    return false;
}

void onFinish(const RunEvent& e) {
    const std::string map = race::currentMapName();
    const std::string uid = race::currentMapUid();
    const std::string key = !uid.empty() ? uid : fileSafe(map);
    const int best = bestTime(key);
    const bool pb = best < 0 || e.raceTime < best;
    if (pb) setBestTime(key, e.raceTime);
    const bool wanted = g_settings.onFinish == 2 || (g_settings.onFinish == 1 && pb);
    const std::string time = formatTime(e.raceTime);
    const std::string before = best < 0 ? std::string("no best saved before") : (pb ? "best was " : "best ") + formatTime(best);
    pluginLog("clips: finish %s on \"%s\" (%s): %s", time.c_str(), map.c_str(), before.c_str(),
              !wanted ? (g_settings.onFinish == 0 ? "not saved (Save on finish is off)" : "not saved (not a personal best)")
                      : (recording() ? "saving the run" : "not saved (not recording)"));
    RunMarker run;
    run.runStart = e.runStart;
    run.finishAt = e.finishAt;
    run.raceTime = e.raceTime;
    run.pb = pb;
    run.map = map;
    run.saved = wanted && recording() && save(e.runStart - g_settings.before, e.finishAt + g_settings.after, map, time, time);
    g_runs.add(run);
}

// A finished run from the list (Save last run, the page's Save): its start minus Before start to its finish plus After
// finish, as far as the buffer still holds it. Also after a restart, a respawn or a new run.
void saveRun(RunMarker& run, const char* how) {
    const std::string time = formatTime(run.raceTime);
    if (!recording()) {
        pluginLog("clips: %s: not recording (%s)", how, statusText().c_str());
        showToast("Not recording", false);
        return;
    }
    const double from = run.runStart - g_settings.before, to = run.finishAt + g_settings.after;
    const InBuffer in = spanInBuffer(from, to, g_state.oldest);
    if (in == InBuffer::Gone) {
        pluginLog("clips: %s: the run %s is no longer in the buffer", how, time.c_str());
        showToast("Run no longer in the buffer", false);
        return;
    }
    pluginLog("clips: %s: saving the run %s%s (finished %.0f s ago)%s", how, time.c_str(), run.pb ? " (personal best)" : "",
              g_state.now - run.finishAt, in == InBuffer::Part ? ", its start no longer in the buffer: from the oldest second kept" : "");
    run.saved = save(from, to, run.map, time, time);
}

void saveLastRun() {
    RunMarker* run = g_runs.last();
    if (!run) {
        showToast("No finished run yet", false);
        return;
    }
    if (run->saved) {
        showToast("Run already saved", true);
        return;
    }
    saveRun(*run, "last run key");
}

// The run that runs now, from its start (minus Before start) to now.
void saveRunSoFar() {
    if (!recording()) {
        pluginLog("clips: run so far: not recording (%s)", statusText().c_str());
        showToast("Not recording", false);
        return;
    }
    if (!g_tracker.running()) {
        showToast("No run now", false);
        return;
    }
    const std::string time = formatTime(static_cast<int>((g_state.now - g_tracker.runStart()) * 1000.0));
    save(g_tracker.runStart() - g_settings.before, g_state.now, race::currentMapName(), std::string(), "run so far " + time);
}

void saveLast() {
    if (!recording()) {
        pluginLog("clips: save key: not recording (%s)", statusText().c_str());
        showToast("Not recording", false);
        return;
    }
    save(g_state.now - g_settings.keySeconds, g_state.now, race::currentMapName(), std::string(), "last " + std::to_string(g_settings.keySeconds) + " s");
}

void raceProgress(unsigned race, int passed, bool finished, int lastTime) {
    SectorClip sector;
    if (!g_checkpoints.update(race, passed, finished, lastTime, sector)) return;
    if (!recording() || !g_tracker.running()) return;
    const double start = g_tracker.runStart();
    const double from = sector.fromMs < 0 ? start - g_settings.before : start + sector.fromMs / 1000.0;
    const double to = start + sector.toMs / 1000.0 + 1.0;
    const std::string cp = "CP" + std::to_string(sector.index), time = formatTime(sector.toMs);
    save(from, to, race::currentMapName(), cp + "_" + time, cp + " " + time);
}

} // namespace

void boot(Config& config, const Bridge& bridge) {
    shutdown();
    g_config = &config;
    g_bridge = bridge;
    g_support = g_bridge.state ? g_bridge.state(g_state) : Support::Missing;
    g_settings = readSettings();
}

void shutdown() {
    g_config = nullptr;
    g_bridge = Bridge();
    g_support = Support::Missing;
    g_state = State();
    g_runs = RunLog();
    g_toast = Toast();
    g_bestsRead = false;
    forget();
    g_missed = false;
}

void forget() {
    g_open.clear();
    // The run may be another one, on another map, when it is on again.
    g_tracker = RunTracker();
    g_checkpoints = CheckpointTracker();
    g_passed = 0;
    g_crossedAt = -1.0;
    g_checkpointTime = -1;
    g_missed = true;
}

void update() {
    if (!g_config || !g_bridge.state) return;
    g_settings = readSettings();
    State state;
    g_support = g_bridge.state(state);
    if (g_support != Support::Works) {
        g_state = State();
        return;
    }
    if (state.status == State::Failed && (g_state.status != State::Failed || g_state.message != state.message))
        pluginLog("clips: can't record: %s", state.message.c_str());
    g_state = state;

    race::Times t;
    RaceSample s;
    s.valid = race::raceTimes(t);
    if (s.valid) {
        s.race = t.race;
        s.started = t.started;
        s.finished = t.finished;
        s.time = t.time;
        if (t.times.size() > g_passed) g_crossedAt = g_state.now;
        if (t.times.size() < g_passed || t.times.empty()) g_checkpointTime = -1; // restarted
        g_passed = t.times.size();
        if (g_missed && !t.times.empty()) g_checkpointTime = t.times.back();
        g_missed = false;
    }
    RunEvent e = g_tracker.update(g_state.now, s);
    if (e.kind == RunEvent::Start) g_crossedAt = -1.0;
    if (e.kind == RunEvent::Finish) {
        if (g_crossedAt > e.runStart) e.finishAt = std::min(g_crossedAt, e.finishAt);
        if (g_settings.enabled) onFinish(e);
    }
    if (g_settings.enabled && g_settings.checkpointClips) {
        // Only the times a checkpoint event has confirmed: the last one may be the finish's.
        int passed = 0;
        while (passed < static_cast<int>(t.times.size()) && t.times[static_cast<size_t>(passed)] <= g_checkpointTime) passed++;
        raceProgress(s.valid ? t.race : 0, passed, t.finished, passed > 0 ? t.times[static_cast<size_t>(passed) - 1] : -1);
    }
}

void onCheckpoint(int timeMs) { g_checkpointTime = timeMs; }

void onSaved(int id, bool ok, const std::string& message, float length) {
    const auto it = g_open.find(id);
    if (it == g_open.end()) return;
    const std::string what = it->second;
    g_open.erase(it);
    if (ok) pluginLog("clips: saved %s (%.1f s)", what.c_str(), length);
    else pluginLog("clips: %s not saved: %s", what.c_str(), message.c_str());
    if (!g_settings.toast) return;
    // A run's time as it is ("Clip saved 0:42.37"), the others in brackets ("Clip saved (last 30 s)").
    const bool time = !what.empty() && what[0] >= '0' && what[0] <= '9';
    if (ok) showToast("Clip saved " + (time ? what : "(" + what + ")"), true);
    else showToast("Clip not saved", false);
}

void run(Action action) {
    if (g_support != Support::Works) return;
    if (!g_settings.enabled) {
        showToast("Instant replay is off", false);
        return;
    }
    switch (action) {
        case Action::SaveLast: saveLast(); break;
        case Action::SaveLastRun: saveLastRun(); break;
        case Action::SaveRunSoFar: saveRunSoFar(); break;
    }
}

void saveRun(int id) {
    if (RunMarker* r = g_runs.find(id)) saveRun(*r, "the page's Save");
}

Support support() { return g_support; }
const State& state() { return g_state; }
Settings settings() { return g_settings; }
const RunLog& runs() { return g_runs; }
bool running() { return g_tracker.running(); }
const Toast& toast() { return g_toast; }

std::string statusText() {
    switch (g_state.status) {
        case State::Off: return "Off";
        case State::Starting: return "Starting";
        case State::Paused: return "Paused (video export or photo)";
        case State::Failed: return "Can't record: " + g_state.message;
        case State::Running: break;
    }
    char text[128];
    std::snprintf(text, sizeof(text), "Recording %dx%d, %.0f s in memory (%.0f MB)", g_state.width, g_state.height,
                  g_state.oldest < 0.0 ? 0.0 : std::max(0.0, g_state.now - g_state.oldest), static_cast<double>(g_state.bytes) / 1048576.0);
    return text;
}

} // namespace clips
} // namespace tmvs
