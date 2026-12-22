#include "misc/internal.h"
#include "engine.h"
#include "log.h"
#include "menu.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>

// Split times: at each checkpoint, in the moment the game registers it (the race's own list of
// checkpoint times, engine::raceTimes), the time and the car's speed there against a reference: the
// map's record from TMX (fetched by itself once per map), the ghost you race against (the race's
// fastest opponent ghost, engine::raceGhostTimes), your best run on this map, or a replay file. A
// sector clock runs between checkpoints (time against time). The splits stay until the run is
// restarted; after the finish each sector's time, and the Session panel: attempts, best, median and
// last times, the theoretical best from your best sectors, the spread of your sectors, respawns and
// each sector's top and average speed. Nothing says where a checkpoint is.
namespace tmshaders {
namespace misc {
namespace splits {
namespace {

constexpr int kVisibleRows = 5;    // checkpoint rows in view (the rest scroll)
constexpr size_t kMaxRows = 200;   // rows kept in the table
constexpr float kFontScale = 0.9f; // the panels' text
constexpr float kBigScale = 1.5f;  // the delta

struct ReplayFile {
    std::wstring path;
    std::string uid, driver;
    int time = -1;
};

struct Reference {
    const char* label = "";
    std::vector<int> times;    // race time at each checkpoint, the finish last
    std::vector<float> speeds; // m/s at each (-1: unknown)
    std::string note;          // why another one is used ("" none)
};

struct Checkpoint {
    int time = 0;
    float speed = -1.0f; // m/s, -1 unknown
};

struct SectorSpeed {
    float top = 0.0f, sum = 0.0f, seconds = 0.0f; // m/s; sum of speed x time
};

struct Run {
    std::vector<Checkpoint> cps;
    std::vector<SectorSpeed> sectors; // by sector (the checkpoints passed before it)
    int respawnsAtStart = 0, respawns = 0;
    int skipped = 0; // checkpoints passed before I saw the run (split times switched on in it): its splits are not whole
    bool started = false, finished = false;
};

struct State {
    const void* map = nullptr;
    std::string uid;
    // Your best run on this map (its file): times and speeds at each checkpoint.
    std::vector<int> best;
    std::vector<float> bestSpeeds;
    // Your best time of each sector from everything of yours on this map: your best run, every finished
    // run, your replays in Tracks\Replays (its file's third line, so it outlives the session).
    std::vector<int> bestSectors;
    // The map's record (TMX) and a replay file you chose: two slots, each with a line for the page.
    Replay record, file;
    std::wstring filePath;
    std::string recordNote, fileNote;
    std::wstring triedRecord; // the record file loaded (or failed) last: not read again every frame
    // The run.
    const void* race = nullptr;
    int lastPassed = 0, lastTime = 0;
    Run run;
    Reference finishedReference; // the reference when the run finished
    bool finishedIsBest = false;
    // The last checkpoint's comparison (stays until the run restarts).
    bool haveDelta = false;
    int delta = 0, deltaIndex = 0;
    float speedDelta = 0.0f;
    bool haveSpeedDelta = false;
    // For the finish effect.
    bool finishPending = false;
    int finishTime = 0;
    bool finishBest = false;
    // Speed from the car's positions (when the engine's isn't readable) and the frame clock.
    float measured = 0.0f, lastPos[3] = {};
    bool havePos = false;
    double lastPosTime = 0.0, lastFrameTime = 0.0; // s (now())
    // The race times read this frame.
    engine::RaceTimes times;
    bool timesValid = false;
    DWORD validTick = 0; // the last frame the race times were read (0 none)
    // This map's session.
    int attempts = 0;
    std::vector<int> finishes;
    std::vector<std::vector<int>> sectorTimes; // each finished run's sector times
    Run lastFinished;
};
State g;

// Local replays: the folders read on a thread (thousands of files: only their headers).
std::mutex g_listLock;
std::vector<ReplayFile> g_list;
std::atomic<bool> g_scanning{false};
bool g_scanned = false;

// Your replays of the map loaded: their sectors, read on a thread once per map after the scan.
struct SectorsJob {
    std::string uid;
    std::vector<int> sectors; // the best of each sector
    int files = 0;
    bool ready = false;
};
std::mutex g_jobLock;
SectorsJob g_job;
std::atomic<bool> g_jobRunning{false};
std::string g_jobUid; // the map the job ran (or runs) for

double now() {
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return static_cast<double>(t.QuadPart) / static_cast<double>(f.QuadPart);
}

std::wstring trackManiaFolder() {
    std::wstring dir = log::dataDir(); // Documents\TrackMania\TMVS
    const size_t slash = dir.find_last_of(L"\\/");
    return slash == std::wstring::npos ? dir : dir.substr(0, slash);
}

void scanFolder(const std::wstring& folder, int depth, std::vector<ReplayFile>& out) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((folder + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        const std::wstring path = folder + L"\\" + name;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth > 0) scanFolder(path, depth - 1, out);
        } else if (name.size() > 11 && _wcsicmp(name.c_str() + name.size() - 11, L".Replay.Gbx") == 0) {
            Replay r;
            std::string error;
            if (!readReplayHeader(path, r, error)) continue;
            ReplayFile f;
            f.path = path;
            f.uid = r.mapUid;
            f.driver = r.driver;
            f.time = r.raceTime;
            out.push_back(f);
        }
    } while (FindNextFileW(h, &fd) && out.size() < 50000);
    FindClose(h);
}

void startScan() {
    if (g_scanning.exchange(true)) return;
    g_scanned = true;
    std::thread([] {
        std::vector<ReplayFile> found;
        scanFolder(trackManiaFolder() + L"\\Tracks\\Replays", 3, found);
        scanFolder(dataFolder(L"Replays"), 0, found);
        TMVS_LOG("misc: split times: %zu replays found", found.size());
        std::lock_guard<std::mutex> lock(g_listLock);
        g_list.swap(found);
        g_scanning = false;
    }).detach();
}

std::wstring bestFile(const std::string& uid) {
    std::wstring name;
    for (char c : uid) name += (isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-') ? static_cast<wchar_t>(c) : L'_';
    return dataFolder(L"splits") + L"\\" + name + L".txt";
}

// The file: your best run's times (ms) on the first line, its speeds (km/h x 10, -1 unknown) on the
// second, your best time of each sector (ms, from all your runs and replays) on the third.
void loadBest() {
    g.best.clear();
    g.bestSpeeds.clear();
    g.bestSectors.clear();
    if (g.uid.empty()) return;
    FILE* f = _wfopen(bestFile(g.uid).c_str(), L"r");
    if (!f) return;
    char line[16384];
    for (int row = 0; row < 3 && fgets(line, sizeof(line), f); row++) {
        const char* p = line;
        char* end = nullptr;
        for (long v = strtol(p, &end, 10); end != p && g.best.size() < 4096 && g.bestSectors.size() < 4096; v = strtol(p, &end, 10)) {
            if (row == 0) g.best.push_back(static_cast<int>(v));
            else if (row == 1) g.bestSpeeds.push_back(v < 0 ? -1.0f : static_cast<float>(v) / 36.0f);
            else g.bestSectors.push_back(static_cast<int>(v));
            p = end;
        }
    }
    fclose(f);
    if (g.bestSpeeds.size() != g.best.size()) g.bestSpeeds.assign(g.best.size(), -1.0f);
}

// Into a file beside it that then replaces the old one: a crash or a full disk never leaves half a best run.
void saveBest() {
    const std::wstring path = bestFile(g.uid), temp = path + L".tmp";
    FILE* f = _wfopen(temp.c_str(), L"w");
    if (!f) {
        TMVS_LOG("misc: split times: your best run can't be saved (error %d)", errno);
        return;
    }
    for (size_t i = 0; i < g.best.size(); i++) fprintf(f, "%s%d", i ? " " : "", g.best[i]);
    fprintf(f, "\n");
    for (size_t i = 0; i < g.bestSpeeds.size(); i++) fprintf(f, "%s%d", i ? " " : "", g.bestSpeeds[i] < 0.0f ? -1 : static_cast<int>(g.bestSpeeds[i] * 36.0f + 0.5f));
    fprintf(f, "\n");
    for (size_t i = 0; i < g.bestSectors.size(); i++) fprintf(f, "%s%d", i ? " " : "", g.bestSectors[i]);
    fprintf(f, "\n");
    const bool written = !ferror(f);
    if (fclose(f) == 0 && written && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return;
    TMVS_LOG("misc: split times: your best run can't be saved (error %lu)", GetLastError());
    DeleteFileW(temp.c_str());
}

void timeText(char* out, size_t size, int ms) {
    const int a = ms < 0 ? -ms : ms;
    if (a >= 60000) snprintf(out, size, "%d:%02d.%03d", a / 60000, a / 1000 % 60, a % 1000);
    else snprintf(out, size, "%d.%03d", a / 1000, a % 1000);
}

void deltaText(char* out, size_t size, int ms) {
    char t[32];
    timeText(t, sizeof(t), ms);
    snprintf(out, size, "%c%s", ms > 0 ? '+' : (ms < 0 ? '-' : ' '), t);
}

OverlayLook g_look; // the look of the panel being drawn (kind 0: Classic, the colours below)

ImVec4 deltaColour(int ms) {
    if (g_look.themed()) return ms > 0 ? g_look.behind : (ms < 0 ? g_look.ahead : g_look.text);
    return ms > 0 ? ImVec4(1.0f, 0.38f, 0.32f, 1.0f) : (ms < 0 ? ImVec4(0.35f, 0.75f, 1.0f, 1.0f) : ImVec4(0.9f, 0.9f, 0.9f, 1.0f));
}

// Faster is better: blue for more speed than the reference.
ImVec4 speedColour(float kmh) {
    if (g_look.themed()) return kmh < -0.5f ? g_look.behind : (kmh > 0.5f ? g_look.ahead : g_look.text);
    return kmh < -0.5f ? ImVec4(1.0f, 0.38f, 0.32f, 1.0f) : (kmh > 0.5f ? ImVec4(0.35f, 0.75f, 1.0f, 1.0f) : ImVec4(0.9f, 0.9f, 0.9f, 1.0f));
}

bool loadReplay(const std::wstring& path, bool record) {
    Replay r;
    std::string error;
    std::string& note = record ? g.recordNote : g.fileNote;
    if (!readReplay(path, r, error)) {
        note = "can't read it: " + error;
        return false;
    }
    if (r.mapUid != g.uid) {
        note = "another map's replay";
        return false;
    }
    char line[160], t[32];
    timeText(t, sizeof(t), r.raceTime);
    snprintf(line, sizeof(line), "%s, %s", r.driver.empty() ? "?" : r.driver.c_str(), t);
    note = line;
    TMVS_LOG("misc: split times: %s loaded (%s, %zu checkpoints, %s)", record ? "the record" : "a replay", line, r.checkpoints.size(),
             r.speeds.empty() ? "no speeds" : "with speeds");
    if (record) {
        g.record = r;
    } else {
        g.file = r;
        g.filePath = path;
    }
    return true;
}

Reference fromBest(const char* note) {
    Reference r;
    r.label = "best";
    r.times = g.best;
    r.speeds = g.bestSpeeds;
    r.note = note ? note : "";
    return r;
}

Reference fromReplay(const Replay& replay, const char* label) {
    Reference r;
    r.label = label;
    r.times = replay.checkpoints;
    for (int t : r.times) r.speeds.push_back(speedAt(replay, t));
    return r;
}

// The comparison in use: TM Nations ESWC has only your best (its maps are not on TMX, its ghosts'
// checkpoint times are not read, and the replay files found are Nations Forever's).
int compareMode() {
    return engine::legacy() ? static_cast<int>(kCompareBest) : settings().splitCompare;
}

// What the run is compared with now.
Reference reference() {
    switch (compareMode()) {
    case kCompareRecord:
        if (!g.record.checkpoints.empty()) return fromReplay(g.record, "record");
        return fromBest(tmx::knownMissing(g.uid) ? "not on TMX" : (tmx::status().state == tmx::State::Busy ? "fetching the record" : (g.recordNote.empty() ? "no record yet" : "record not readable")));
    case kCompareGhost: {
        Reference r;
        int time = -1;
        if (engine::raceGhostTimes(r.times, time)) {
            r.label = "ghost";
            r.speeds.assign(r.times.size(), -1.0f);
            return r;
        }
        return fromBest("no ghost in the race");
    }
    case kCompareReplay:
        if (!g.file.checkpoints.empty()) return fromReplay(g.file, "replay");
        return fromBest("no replay chosen");
    default:
        return fromBest(nullptr);
    }
}

std::vector<int> sectorsOf(const std::vector<int>& times);

// Your best sectors take any faster one from `sectors` (a run or replay of this map with as many
// checkpoints; another count is another layout and is left out). Saved when one got faster.
void mergeSectors(const std::vector<int>& sectors, const char* from) {
    if (sectors.empty() || g.uid.empty()) return;
    bool better = false;
    if (g.bestSectors.size() != sectors.size()) {
        // Another count: taken only while there is none yet or it matches your best run's.
        if (!g.bestSectors.empty() && (g.best.empty() || g.best.size() != sectors.size())) return;
        g.bestSectors = sectors;
        better = true;
    } else {
        for (size_t i = 0; i < sectors.size(); i++) {
            if (sectors[i] > 0 && sectors[i] < g.bestSectors[i]) {
                g.bestSectors[i] = sectors[i];
                better = true;
            }
        }
    }
    if (better) {
        saveBest();
        int sum = 0;
        for (int v : g.bestSectors) sum += v;
        TMVS_LOG("misc: split times: your best sectors now add up to %d ms (from %s)", sum, from);
    }
}

// Reads your replays of this map (not the downloaded records) on a thread: the best of each sector
// among those with the most common checkpoint count. Yours: driven by a name found in the game's
// Autosaves folder (only your own runs land there), so someone else's replay you saved does not
// count as yours; without any autosave, every replay of the map counts.
void startSectorsJob() {
    if (g_jobRunning || g_scanning || !g_scanned || g.uid.empty() || g_jobUid == g.uid) return;
    g_jobUid = g.uid;
    const std::wstring downloads = dataFolder(L"Replays");
    std::vector<std::wstring> paths;
    {
        std::lock_guard<std::mutex> lock(g_listLock);
        std::vector<std::string> mine;
        for (const ReplayFile& f : g_list) {
            if (f.path.find(L"\\Autosaves\\") != std::wstring::npos && !f.driver.empty() && std::find(mine.begin(), mine.end(), f.driver) == mine.end()) {
                mine.push_back(f.driver);
            }
        }
        for (const ReplayFile& f : g_list) {
            if (f.uid != g.uid || f.path.compare(0, downloads.size(), downloads) == 0) continue;
            if (!mine.empty() && std::find(mine.begin(), mine.end(), f.driver) == mine.end()) continue;
            paths.push_back(f.path);
        }
    }
    if (paths.empty()) return;
    g_jobRunning = true;
    std::thread([paths, uid = g.uid] {
        std::vector<std::vector<int>> all;
        for (const std::wstring& path : paths) {
            Replay r;
            std::string error;
            if (readReplay(path, r, error) && r.mapUid == uid) all.push_back(sectorsOf(r.checkpoints));
        }
        size_t common = 0, most = 0;
        for (const std::vector<int>& a : all) {
            size_t n = 0;
            for (const std::vector<int>& b : all) n += a.size() == b.size() ? 1 : 0;
            if (n > most) {
                most = n;
                common = a.size();
            }
        }
        SectorsJob job;
        job.uid = uid;
        for (const std::vector<int>& a : all) {
            if (a.size() != common) continue;
            job.files++;
            if (job.sectors.empty()) job.sectors = a;
            for (size_t i = 0; i < a.size(); i++) job.sectors[i] = std::min(job.sectors[i], a[i]);
        }
        job.ready = true;
        std::lock_guard<std::mutex> lock(g_jobLock);
        g_job = job;
        g_jobRunning = false;
    }).detach();
}

void newRun() {
    g.run = Run();
    g.run.respawnsAtStart = engine::respawns();
    g.haveDelta = false;
    g.haveSpeedDelta = false;
}

void newMap(const void* map) {
    g.map = map;
    g.validTick = 0;
    g.uid = map ? engine::currentMapUid() : std::string();
    g.record = Replay();
    g.file = Replay();
    g.filePath.clear();
    g.recordNote.clear();
    g.fileNote.clear();
    g.triedRecord.clear();
    g.race = nullptr;
    g.lastPassed = g.lastTime = 0;
    newRun();
    g.finishedReference = Reference();
    g.attempts = 0;
    g.finishes.clear();
    g.sectorTimes.clear();
    g.lastFinished = Run();
    loadBest();
    mergeSectors(sectorsOf(g.best), "your best run");
    // The record downloaded before for this map comes back by itself (no request).
    const std::wstring cached = tmx::cached(g.uid);
    if (!cached.empty()) {
        g.triedRecord = cached;
        loadReplay(cached, true);
    }
}

// The car's speed now: the engine's (the physics' world speed), else from its positions.
float carSpeed() {
    float v = 0.0f;
    if (engine::carSpeed(v)) return v;
    engine::CarPose pose;
    const double t = now();
    if (!engine::carPose(pose)) {
        g.havePos = false;
        return -1.0f;
    }
    if (g.havePos) {
        const float dt = static_cast<float>(t - g.lastPosTime);
        if (dt > 0.02f) {
            const float d[3] = {pose.position[0] - g.lastPos[0], pose.position[1] - g.lastPos[1], pose.position[2] - g.lastPos[2]};
            const float m = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / dt;
            if (m < 300.0f) g.measured = g.measured * 0.6f + m * 0.4f; // a respawn's jump is no speed
        } else {
            return g.measured;
        }
    }
    memcpy(g.lastPos, pose.position, sizeof(g.lastPos));
    g.lastPosTime = t;
    g.havePos = true;
    return g.measured;
}

std::vector<int> sectorsOf(const std::vector<int>& times) {
    std::vector<int> out;
    for (size_t i = 0; i < times.size(); i++) out.push_back(times[i] - (i ? times[i - 1] : 0));
    return out;
}

int median(std::vector<int> v) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v.size() % 2 ? v[v.size() / 2] : (v[v.size() / 2 - 1] + v[v.size() / 2]) / 2;
}

// Your best time for each sector (all sources, see mergeSectors).
const std::vector<int>& bestSectors() {
    return g.bestSectors;
}

// The checkpoints a run I see for the first time has behind it. With lap times its clock starts again at each lap: the
// last checkpoint's time is then ahead of the clock, and the lap is whole.
int passedBefore(const engine::RaceTimes& rt) {
    const int last = rt.passed > 0 && rt.count > 0 ? rt.times[(rt.passed - 1) % rt.count] : -1;
    return last > rt.time + 50 ? 0 : rt.passed;
}

// After a while without me (split times and finish effects off): the race no longer has the time of the last checkpoint
// I noted, so it was restarted meanwhile, with as many checkpoints passed by now.
bool anotherRun(const engine::RaceTimes& rt) {
    if (g.run.cps.empty() || g.run.finished || rt.count <= 0 || g.lastPassed <= 0 || rt.passed < g.lastPassed) return false;
    const int t = rt.times[(g.lastPassed - 1) % rt.count];
    return t >= 0 && t != g.run.cps.back().time;
}

} // namespace

void update() {
    const void* map = engine::currentMap();
    if (map != g.map) newMap(map);
    // The record: fetched by itself (once per map, never twice; tmx.cpp throttles), loaded when there.
    if (settings().splits && compareMode() == kCompareRecord && !g.uid.empty() && g.record.checkpoints.empty()) {
        tmx::want(g.uid);
        const tmx::Status t = tmx::status();
        if (t.state == tmx::State::Done && t.uid == g.uid && !t.file.empty() && t.file != g.triedRecord) {
            g.triedRecord = t.file;
            loadReplay(t.file, true);
        }
    }
    // Your replays of this map: their sectors count for your best sectors (once per map). Not in TM
    // Nations ESWC (the replays read are Nations Forever's).
    if (settings().splits && !g.uid.empty() && !engine::legacy()) {
        if (!g_scanned) startScan();
        startSectorsJob();
        SectorsJob job;
        {
            std::lock_guard<std::mutex> lock(g_jobLock);
            if (g_job.ready && g_job.uid == g.uid) {
                job = g_job;
                g_job.ready = false;
            }
        }
        if (job.ready && !job.sectors.empty()) {
            TMVS_LOG("misc: split times: %d of your replays of this map read for their sectors", job.files);
            mergeSectors(job.sectors, "your replays");
        }
    }
    const double clock = now();
    const float dt = g.lastFrameTime > 0.0 ? static_cast<float>(std::min(clock - g.lastFrameTime, 0.2)) : 0.0f;
    const bool away = g.lastFrameTime > 0.0 && clock - g.lastFrameTime > 1.0;
    g.lastFrameTime = clock;
    g.timesValid = map && engine::raceTimes(g.times);
    if (!g.timesValid) return;
    g.validTick = engine::tickStamp();
    const engine::RaceTimes& rt = g.times;
    // A restart (the clock or the count went back) or another race: a new run.
    if (rt.race != g.race || rt.passed < g.lastPassed || rt.time + 500 < g.lastTime || (away && anotherRun(rt))) {
        g.race = rt.race;
        newRun();
        g.run.skipped = passedBefore(rt);
        g.lastPassed = rt.passed;
    }
    Run& run = g.run;
    if (!run.started && rt.started && rt.time > 300) {
        run.started = true;
        g.attempts++;
    }
    const float speed = carSpeed();
    if (run.started && !run.finished && speed >= 0.0f && dt > 0.0f) {
        const size_t k = run.cps.size();
        if (run.sectors.size() <= k) run.sectors.resize(k + 1);
        SectorSpeed& sector = run.sectors[k];
        sector.top = std::max(sector.top, speed);
        sector.sum += speed * dt;
        sector.seconds += dt;
    }
    run.respawns = engine::respawns() - run.respawnsAtStart;
    while (g.lastPassed < rt.passed && !run.finished) {
        const int k = g.lastPassed++;
        int t = rt.count > 0 ? rt.times[k % rt.count] : -1;
        if (t < 0 || t > rt.time + 50) t = rt.time;
        Checkpoint cp;
        cp.time = t;
        cp.speed = speed;
        run.cps.push_back(cp);
        const Reference ref = reference();
        if (static_cast<size_t>(k) < ref.times.size()) {
            g.haveDelta = true;
            g.delta = t - ref.times[k];
            g.deltaIndex = k;
            g.haveSpeedDelta = speed >= 0.0f && static_cast<size_t>(k) < ref.speeds.size() && ref.speeds[k] >= 0.0f;
            g.speedDelta = g.haveSpeedDelta ? (speed - ref.speeds[k]) * 3.6f : 0.0f;
        }
    }
    g.lastPassed = rt.passed;
    if (rt.finished && !run.finished && !run.cps.empty()) {
        run.finished = true;
        if (run.cps.back().time != rt.time) {
            Checkpoint cp;
            cp.time = rt.time;
            cp.speed = speed;
            run.cps.push_back(cp);
        }
        std::vector<int> times;
        for (const Checkpoint& cp : run.cps) times.push_back(cp.time);
        // Without its first checkpoints the run would be a reference with the wrong checkpoint in every row.
        const bool whole = run.skipped == 0;
        const bool better = whole && (g.best.empty() || rt.time < g.best.back());
        g.finishedReference = reference();
        g.finishedIsBest = better;
        g.finishes.push_back(rt.time);
        if (whole) {
            g.sectorTimes.push_back(sectorsOf(times));
            mergeSectors(g.sectorTimes.back(), "this run");
        }
        g.lastFinished = run;
        if (better && !g.uid.empty()) {
            g.best = times;
            g.bestSpeeds.clear();
            for (const Checkpoint& cp : run.cps) g.bestSpeeds.push_back(cp.speed);
            saveBest();
        }
        g.finishPending = true;
        g.finishTime = rt.time;
        g.finishBest = better;
        char t[32];
        timeText(t, sizeof(t), rt.time);
        TMVS_LOG("misc: split times: finished in %s after %zu checkpoints, %d respawns%s", t, run.cps.size(), run.respawns,
                 better ? " (your best)" : (whole ? "" : " (seen only from the middle: not saved)"));
    }
    g.lastTime = rt.time;
}

bool takeFinish(int& time, bool& best) {
    if (!g.finishPending) return false;
    g.finishPending = false;
    time = g.finishTime;
    best = g.finishBest;
    return true;
}

bool wanted() {
    // Until the run restarts or the map changes, also once the race stopped checking its player.
    // A frame whose race times weren't readable (the 2006 engine: its race clock not moved since the frame before,
    // a start time ahead of the clock) doesn't take the panel away for that frame: 1 s after the last good read.
    return settings().splits && g.map && (g.timesValid || !g.run.cps.empty() || (g.validTick && GetTickCount() - g.validTick < 1000));
}

namespace {

unsigned g_panelWrites = 0; // settings changed by a drag of the player's (the log once a minute)

void setWidth(float pixels) {
    settings().splitWidth = std::clamp(pixels / screenScale(), 160.0f, 800.0f);
}

// A window let go of moved but kept its size: dragged away (it detaches). A changed size is a resize
// (an edge on the left moves the window too) and keeps it attached.
bool draggedAway(ImVec2 before, ImVec2 placed, ImVec2 size, float width) {
    return fabsf(size.x - width) <= 0.5f && (fabsf(placed.x - before.x) > 0.5f || fabsf(placed.y - before.y) > 0.5f);
}

// Themed panels: `font` at exactly `px` for the next items. Every font at the same pixel size has the same line height,
// so a themed font never changes a window's height; fontEnd puts the panel's own text size back.
void fontBegin(ImFont* font, float px) {
    ImGui::PushFont(font);
    ImGui::SetWindowFontScale(px / font->FontSize);
}

void fontEnd(float px) {
    ImGui::PopFont();
    ImGui::SetWindowFontScale(px / ImGui::GetFont()->FontSize);
}

// Stadium's table cells (Horizon's tables): the theme's monospaced font, right-aligned (the digits stand in columns) or
// left, with letter spacing for the heads. The cell is as high as the panel's own text line, whatever the font, so a
// row's height never depends on it.
float g_cellSize = 0.64f, g_headSize = 0.54f; // the digits' and the heads' size against the text line (the split panel has room for more)

void cellText(const OverlayLook& look, const char* text, const ImVec4& colour, bool right, float spacing = 0.0f, float size = 0.0f, ImFont* font = nullptr) {
    if (size <= 0.0f) size = g_cellSize;
    if (!font) font = look.mono;
    const float line = ImGui::GetTextLineHeight(), px = floorf(line * size + 0.5f), avail = ImGui::GetContentRegionAvail().x;
    const size_t n = strlen(text);
    float w = spacing * (n > 1 ? static_cast<float>(n - 1) : 0.0f);
    for (size_t i = 0; i < n; i++) w += font->CalcTextSizeA(px, FLT_MAX, 0.0f, text + i, text + i + 1).x;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    float x = at.x + (right && avail > w ? avail - w : 0.0f);
    // On the baseline of the panel's own text (the labels beside it), whatever the cell font's size.
    const float y = at.y + ImGui::GetFont()->Ascent * (line / ImGui::GetFont()->FontSize) - font->Ascent * (px / font->FontSize);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 col = ImGui::GetColorU32(colour);
    if (spacing <= 0.0f) {
        dl->AddText(font, px, ImVec2(floorf(x), floorf(y)), col, text);
    } else {
        for (size_t i = 0; i < n; i++) {
            dl->AddText(font, px, ImVec2(floorf(x), floorf(y)), col, text + i, text + i + 1);
            x += font->CalcTextSizeA(px, FLT_MAX, 0.0f, text + i, text + i + 1).x + spacing;
        }
    }
    ImGui::Dummy(ImVec2(avail, line));
}

// A table cell: tone 0 plain, 1 muted, 2 in `colour`. Stadium: monospaced and (right) aligned; the others as ImGui draws text.
void put(const OverlayLook& look, const char* text, int tone, const ImVec4& colour, bool right) {
    if (look.stadium()) {
        cellText(look, text, tone == 1 ? look.muted : (tone == 2 ? colour : look.text), right);
        return;
    }
    if (tone == 1) ImGui::TextDisabled("%s", text);
    else if (tone == 2) ImGui::TextColored(colour, "%s", text);
    else ImGui::TextUnformatted(text);
}

// A table head: Stadium's are upper case, light grey, spaced letters in the monospaced font, as WR Hunter's.
void head(const OverlayLook& look, const char* text, bool right) {
    if (!look.stadium()) {
        ImGui::TextDisabled("%s", text);
        return;
    }
    char upper[32];
    size_t i = 0;
    for (; text[i] && i + 1 < sizeof(upper); i++) upper[i] = static_cast<char>(toupper(static_cast<unsigned char>(text[i])));
    upper[i] = 0;
    cellText(look, upper, look.muted, right, ImGui::GetTextLineHeight() * 0.05f, g_headSize);
}

// Stadium's headings: the title font in capitals, as WR Hunter's map name.
void heading(const OverlayLook& look, const char* text, float px) {
    char upper[64];
    size_t i = 0;
    for (; text[i] && i + 1 < sizeof(upper); i++) upper[i] = static_cast<char>(toupper(static_cast<unsigned char>(text[i])));
    upper[i] = 0;
    fontBegin(look.title, px * 1.2f);
    ImGui::TextUnformatted(upper);
    fontEnd(px);
}

ImVec4 darker(const ImVec4& c, float by, float alpha) {
    return ImVec4(c.x * (1.0f - by), c.y * (1.0f - by), c.z * (1.0f - by), alpha);
}

void drawSplitPanel(const Frame& frame, ImVec2& shownPos, ImVec2& shownSize) {
    Settings& s = settings();
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float k = screenScale(), margin = 16.0f * k;
    // Attached: at the top right, where it sat under the minimap (260 px down at 1440p), below the
    // game's map name and author; right at the top it covered them (my test).
    const float width = s.splitWidth * k;
    ImVec2 pos(display.x - width - margin, margin + 260.0f * k);
    if (!s.splitAttached) {
        if (s.splitX < 0.0f) { // just unticked on the page: it stays where it is
            s.splitX = pos.x;
            s.splitY = pos.y;
        }
        pos = ImVec2(s.splitX, s.splitY);
    }
    // A fixed height: the reference line, the delta line, the sector clock and the table's header
    // (their height measured in the frame before, with the menu open and closed), then kVisibleRows
    // checkpoint rows that scroll (the newest at the bottom). Nothing in it changes the window's size.
    const float opacity = settings().splitOpacity;
    g_look = overlayLook();
    g_look.band.w *= opacity;
    const OverlayLook& look = g_look;
    const bool themed = look.themed();
    const PanelStyle panelStyle(opacity);
    const ImGuiStyle& style = ImGui::GetStyle();
    const float r = textScale(), font = ImGui::GetFont()->FontSize * kFontScale * r;
    const float rowHeight = font + style.CellPadding.y * 2.0f, rowsHeight = kVisibleRows * rowHeight + 1.0f;
    const float frameHeight = font + style.FramePadding.y * 2.0f;
    // The top's height kept steady (it shrinks only after 30 frames smaller): a line a pixel taller one frame and
    // shorter the next would make the window and the session panel under it jump (my ESWC test 2026-12-09).
    static float s_top[2] = {};
    static int s_topShrink[2] = {};
    const int menu = frame.menuOpen ? 1 : 0;
    float& top = s_top[menu];
    const float height = (top > 0.0f ? top : style.WindowPadding.y + 6.0f * rowHeight) + rowsHeight + style.WindowPadding.y; // a guess at first
    static WindowPlace s_place;
    s_place.lockHeight = true;
    s_place.before(frame, pos, ImVec2(width, height));
    ImGui::SetNextWindowBgAlpha((themed ? look.bgAlpha : 0.6f) * opacity);
    ImGui::Begin("Split times##misc", nullptr, windowFlags(frame, true));
    ImVec2 p, size;
    if (s_place.after(frame, p, size)) {
        if (draggedAway(pos, p, size, width)) s.splitAttached = false; // it stays where it was put
        else setWidth(size.x);
        if (!s.splitAttached) {
            s.splitX = p.x;
            s.splitY = p.y;
        }
        settingsChanged();
        g_panelWrites++;
    }
    windowChrome(frame, "Split times", true);
    ImGui::SetWindowFontScale(kFontScale * textScale());
    const Reference ref = g.run.finished ? g.finishedReference : reference();
    const engine::RaceTimes& rt = g.times;
    const Run& run = g.run;
    char text[64], speedText[32];
    // 1. What it is compared with (and this run's respawns).
    if (ref.times.empty()) {
        ImGui::TextDisabled("No reference%s%s", ref.note.empty() ? "" : ": ", ref.note.c_str());
    } else {
        timeText(text, sizeof(text), ref.times.back());
        ImGui::TextDisabled("vs %s %s%s%s", ref.label, text, ref.note.empty() ? "" : " - ", ref.note.c_str());
    }
    if (run.respawns > 0) {
        ImGui::SameLine();
        ImGui::TextDisabled("  Respawns: %d", run.respawns);
    }
    // 2. The finish, or the last checkpoint's delta (big), until the run restarts.
    if (themed) {
        // Horizon's WR Hunter strip: a band the width of the panel with the delta in a coloured tab (Stadium: leaning
        // right), the speed and the checkpoint beside it. The band's height is the same in every state.
        const float bigPx = font * kBigScale / kFontScale;
        const float padY = 0.16f * bigPx, boxH = bigPx + 2.0f * padY, gap = 0.4f * bigPx, tabPad = 0.3f * bigPx;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float bandWidth = ImGui::GetContentRegionAvail().x;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(at, ImVec2(at.x + bandWidth, at.y + boxH), ImGui::GetColorU32(look.band), look.radiusWidget);
        const float y0 = at.y + padY * 0.5f, y1 = at.y + boxH - padY * 0.5f, lean = (y1 - y0) * look.skew;
        float x = at.x + tabPad;
        // A delta in its tab at x; x moves to the tab's right end.
        const auto tab = [&](const char* label, const ImVec4& colour) {
            const ImVec2 size = ImGui::CalcTextSize(label);
            const float w = size.x + 2.0f * tabPad + lean;
            const ImU32 fill = ImGui::GetColorU32(darker(colour, 0.32f, 0.92f));
            if (look.skew > 0.0f) {
                const ImVec2 p[4] = {ImVec2(x + lean, y0), ImVec2(x + w, y0), ImVec2(x + w - lean, y1), ImVec2(x, y1)};
                dl->AddConvexPolyFilled(p, 4, fill);
            } else {
                dl->AddRectFilled(ImVec2(x, y0), ImVec2(x + w, y1), fill, look.radiusWidget);
            }
            ImGui::SetCursorScreenPos(ImVec2(x + tabPad + lean * 0.5f, at.y + padY));
            ImGui::TextUnformatted(label);
            x += w + gap;
        };
        // A line of the panel's own text size, centred in the band, at x.
        const auto beside = [&](const ImVec4& colour, const char* label) {
            fontEnd(font);
            ImGui::SetCursorScreenPos(ImVec2(x, at.y + padY + (bigPx - font) * 0.5f));
            ImGui::TextColored(colour, "%s", label);
            x += ImGui::GetItemRectSize().x + gap;
            fontBegin(look.title, bigPx);
        };
        fontBegin(look.title, bigPx);
        if (run.finished) {
            timeText(text, sizeof(text), run.cps.back().time);
            ImGui::SetCursorScreenPos(ImVec2(x, at.y + padY));
            ImGui::TextUnformatted(text);
            x += ImGui::GetItemRectSize().x + gap;
            if (ref.times.size() >= run.cps.size() && !ref.times.empty()) {
                const int total = run.cps.back().time - ref.times[run.cps.size() - 1];
                deltaText(text, sizeof(text), total);
                tab(text, deltaColour(total));
            }
            if (g.finishedIsBest) beside(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "best");
        } else if (g.haveDelta) {
            deltaText(text, sizeof(text), g.delta);
            tab(text, deltaColour(g.delta));
            if (g.haveSpeedDelta) {
                snprintf(speedText, sizeof(speedText), "%+.0f km/h", g.speedDelta);
                beside(speedColour(g.speedDelta), speedText);
            }
            snprintf(speedText, sizeof(speedText), "CP %d", g.deltaIndex + 1);
            beside(look.muted, speedText);
        }
        fontEnd(font);
        ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + boxH));
        ImGui::Dummy(ImVec2(bandWidth, 0.0f));
    } else {
        ImGui::SetWindowFontScale(kBigScale * textScale());
        if (run.finished) {
            timeText(text, sizeof(text), run.cps.back().time);
            ImGui::TextUnformatted(text);
            if (ref.times.size() >= run.cps.size() && !ref.times.empty()) {
                const int total = run.cps.back().time - ref.times[run.cps.size() - 1];
                deltaText(text, sizeof(text), total);
                ImGui::SameLine();
                ImGui::TextColored(deltaColour(total), "%s", text);
            }
            if (g.finishedIsBest) {
                ImGui::SetWindowFontScale(kFontScale * textScale());
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "best");
            }
        } else if (g.haveDelta) {
            deltaText(text, sizeof(text), g.delta);
            ImGui::TextColored(deltaColour(g.delta), "%s", text);
            ImGui::SetWindowFontScale(kFontScale * textScale());
            if (g.haveSpeedDelta) {
                ImGui::SameLine();
                ImGui::TextColored(speedColour(g.speedDelta), "%+.0f km/h", g.speedDelta);
            }
            ImGui::SameLine();
            ImGui::TextDisabled("CP %d", g.deltaIndex + 1);
        } else {
            ImGui::TextDisabled(" ");
        }
    }
    ImGui::SetWindowFontScale(kFontScale * textScale());
    // 3. The sector clock: time since the last checkpoint against the reference's sector (an empty
    //    line without one, so the height stays).
    const size_t passed = run.cps.size();
    if (s.splitBar && g.timesValid && rt.started && !rt.finished && passed < ref.times.size()) {
        const int start = passed ? run.cps[passed - 1].time : 0, refSector = ref.times[passed] - (passed ? ref.times[passed - 1] : 0);
        const int elapsed = std::max(0, rt.time - start);
        const float fraction = refSector > 0 ? static_cast<float>(elapsed) / static_cast<float>(refSector) : 0.0f;
        if (themed) ImGui::PushStyleColor(ImGuiCol_PlotHistogram, darker(fraction <= 1.0f ? look.ahead : look.behind, 0.32f, 0.92f));
        else ImGui::PushStyleColor(ImGuiCol_PlotHistogram, fraction <= 1.0f ? ImVec4(0.30f, 0.70f, 1.0f, 0.9f) : ImVec4(1.0f, 0.35f, 0.30f, 0.9f));
        snprintf(text, sizeof(text), "%.1f / %.1f s", elapsed / 1000.0f, refSector / 1000.0f);
        ImGui::ProgressBar(std::min(fraction, 1.0f), ImVec2(-1.0f, frameHeight), text);
        ImGui::PopStyleColor();
    } else {
        ImGui::Dummy(ImVec2(0.0f, frameHeight));
    }
    // 4. This run's checkpoints under a header that stays, kVisibleRows in view, scrolled to the newest
    //    when one is added (the wheel scrolls them while the menu is open). After the finish: each
    //    sector, its time, your best time of it and the reference's.
    //    The header is a table of its own above a child region with the rows (same column weights, no
    //    scrollbar so the widths match); the child takes no mouse with the menu closed, so it never
    //    keeps a click from the game.
    static size_t s_rows = 0;
    static const float kWeights[] = {0.8f, 1.2f, 1.2f, 1.2f};
    static const float kWeightsThemed[] = {1.0f, 1.2f, 1.2f, 1.2f}; // the themed fonts are wider: "Finish" fits
    static const char* const kRunning[] = {"CP", "Time", "vs ref", "km/h"};
    static const char* const kRunningTips[] = {"Checkpoint", "Race time at the checkpoint", "Behind (red, plus) or ahead (blue, minus) of the reference",
                                               "Your speed at the checkpoint and the difference to the reference's"};
    static const char* const kFinished[] = {"Sector", "Time", "Best", "Ref"};
    static const char* const kFinishedTips[] = {"From one checkpoint to the next", "Your time in this sector, red or blue against the reference",
                                                "Your best time in this sector ever, blue where it beats the reference", "The reference's time in this sector"};
    if (look.stadium()) g_cellSize = 0.72f, g_headSize = 0.6f;
    static const float kWeightsStadium[] = {1.2f, 1.2f, 1.2f, 1.2f}; // monospaced digits are wide: equal columns
    const float* const weights = look.stadium() ? kWeightsStadium : (themed ? kWeightsThemed : kWeights);
    const char* const* names = run.finished ? kFinished : kRunning;
    const char* const* tips = run.finished ? kFinishedTips : kRunningTips;
    if (themed && !look.stadium()) fontBegin(look.label, font);
    if (ImGui::BeginTable("head", 4, ImGuiTableFlags_SizingStretchProp)) {
        for (int c = 0; c < 4; c++) ImGui::TableSetupColumn(names[c], ImGuiTableColumnFlags_WidthStretch, weights[c]);
        ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
        for (int c = 0; c < 4; c++) {
            ImGui::TableNextColumn();
            head(look, names[c], c > 0);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tips[c]);
        }
        ImGui::EndTable();
    }
    if (themed) {
        if (!look.stadium()) fontEnd(font);
        // A hairline under the heads.
        const ImVec2 c = ImGui::GetCursorScreenPos(), wp = ImGui::GetWindowPos();
        const float y = floorf(c.y - style.ItemSpacing.y * 0.5f);
        ImGui::GetWindowDrawList()->AddLine(ImVec2(wp.x + style.WindowPadding.x, y), ImVec2(wp.x + ImGui::GetWindowWidth() - style.WindowPadding.x, y),
                                            ImGui::GetColorU32(look.line));
    }
    top = steadyHeight(top, ImGui::GetCursorPosY(), s_topShrink[menu], 30);
    ImGui::BeginChild("rows", ImVec2(0.0f, rowsHeight), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | (frame.menuOpen ? 0 : ImGuiWindowFlags_NoInputs));
    // (A child's text size is its own scale times the window's: Classic's rows come out a tenth smaller than the heads;
    // themed, they are the panel's size, which is what the five rows' height above counts.)
    ImGui::SetWindowFontScale(themed ? 1.0f : kFontScale * textScale());
    if (ImGui::BeginTable("cps", 4, ImGuiTableFlags_SizingStretchProp)) {
        for (int c = 0; c < 4; c++) ImGui::TableSetupColumn(names[c], ImGuiTableColumnFlags_WidthStretch, weights[c]);
        const std::vector<int> refSectors = sectorsOf(ref.times);
        const std::vector<int>& mine = bestSectors();
        const size_t last = std::min(run.cps.size(), kMaxRows);
        for (size_t i = 0; i < last; i++) {
            const Checkpoint& cp = run.cps[i];
            const int sector = cp.time - (i ? run.cps[i - 1].time : 0);
            ImGui::TableNextRow();
            const bool finishRow = run.finished && i + 1 == run.cps.size();
            // Stadium: the newest row on WR Hunter's blue band (the finish on its red one); no row changes its height.
            if (look.stadium() && i + 1 == last)
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, ImGui::GetColorU32(finishRow ? ImVec4(look.behind.x, look.behind.y, look.behind.z, 0.22f)
                                                                                                : ImVec4(57.0f / 255.0f, 135.0f / 255.0f, 229.0f / 255.0f, 0.35f)));
            ImGui::TableNextColumn();
            if (finishRow) snprintf(text, sizeof(text), "Finish");
            else snprintf(text, sizeof(text), "%zu", i + 1);
            put(look, text, look.stadium() ? 2 : 1, finishRow ? look.behind : look.ahead, false);
            if (run.finished) {
                ImGui::TableNextColumn();
                timeText(text, sizeof(text), sector);
                if (i < refSectors.size()) put(look, text, 2, deltaColour(sector - refSectors[i]), true);
                else put(look, text, 0, ImVec4(), true);
                ImGui::TableNextColumn();
                if (i < mine.size()) {
                    timeText(text, sizeof(text), mine[i]);
                    if (i < refSectors.size() && mine[i] < refSectors[i]) put(look, text, 2, deltaColour(-1), true);
                    else put(look, text, 0, ImVec4(), true);
                }
                ImGui::TableNextColumn();
                if (i < refSectors.size()) {
                    timeText(text, sizeof(text), refSectors[i]);
                    put(look, text, 1, ImVec4(), true);
                }
            } else {
                ImGui::TableNextColumn();
                timeText(text, sizeof(text), cp.time);
                put(look, text, 0, ImVec4(), true);
                ImGui::TableNextColumn();
                if (i < ref.times.size()) {
                    const int d = cp.time - ref.times[i];
                    deltaText(text, sizeof(text), d);
                    put(look, text, 2, deltaColour(d), true);
                }
                ImGui::TableNextColumn();
                if (cp.speed >= 0.0f) {
                    if (i < ref.speeds.size() && ref.speeds[i] >= 0.0f) {
                        const float d = (cp.speed - ref.speeds[i]) * 3.6f;
                        snprintf(speedText, sizeof(speedText), "%.0f %+.0f", cp.speed * 3.6f, d);
                        put(look, speedText, 2, speedColour(d), true);
                    } else {
                        snprintf(speedText, sizeof(speedText), "%.0f", cp.speed * 3.6f);
                        put(look, speedText, 1, ImVec4(), true);
                    }
                }
            }
            if (i + 1 == last && last != s_rows) ImGui::SetScrollHereY(1.0f); // a new row: show it
        }
        ImGui::EndTable();
    }
    s_rows = std::min(run.cps.size(), kMaxRows);
    g_cellSize = 0.64f, g_headSize = 0.54f;
    ImGui::EndChild();
    ImGui::SetWindowFontScale(1.0f);
    shownPos = ImGui::GetWindowPos();
    shownSize = ImGui::GetWindowSize();
    ImGui::End();
}

void drawSessionPanel(const Frame& frame, ImVec2 under, float width, ImVec2& shownPos, ImVec2& shownSize) {
    Settings& s = settings();
    const float k = screenScale();
    // Attached right under the split times with their width (moving or resizing them takes it
    // along); dragged away, it stays where it was put.
    if (!s.sessionAttached && s.sessionX < 0.0f) {
        s.sessionX = under.x;
        s.sessionY = under.y;
    }
    const ImVec2 pos = s.sessionAttached ? under : ImVec2(s.sessionX, s.sessionY);
    const float opacity = settings().splitOpacity;
    g_look = overlayLook();
    g_look.band.w *= opacity;
    const OverlayLook& look = g_look;
    const bool themed = look.themed();
    const PanelStyle panelStyle(opacity);
    static WindowPlace s_place;
    s_place.before(frame, pos, ImVec2(width, 0.0f));
    ImGui::SetNextWindowBgAlpha((themed ? look.bgAlpha : 0.6f) * opacity);
    ImGui::Begin("Session##misc", nullptr, windowFlags(frame, true));
    ImVec2 p, size;
    if (s_place.after(frame, p, size)) {
        if (draggedAway(pos, p, size, width)) s.sessionAttached = false;
        else setWidth(size.x);
        if (!s.sessionAttached) {
            s.sessionX = p.x;
            s.sessionY = p.y;
        }
        settingsChanged();
        g_panelWrites++;
    }
    windowChrome(frame, "Session", true);
    ImGui::SetWindowFontScale(kFontScale * textScale());
    char a[32], b[64];
    const float panelPx = ImGui::GetFont()->FontSize * kFontScale * textScale();
    if (look.stadium()) heading(look, "Session", panelPx); // its own name, like the strips' map name
    // Labelled lines: what it is on the left (with a tooltip), the number on the right.
    const auto row = [&look](const char* label, const char* tip, const char* value, const ImVec4* colour) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%s", label);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
        ImGui::TableNextColumn();
        if (look.stadium()) cellText(look, value, colour ? *colour : look.text, true, 0.0f, 1.0f, look.body); // the label's size and font
        else if (colour) ImGui::TextColored(*colour, "%s", value);
        else ImGui::TextUnformatted(value);
    };
    // Your best sectors (all your runs and replays of this map) and the reference's.
    const std::vector<int>& mine = bestSectors();
    const Reference ref = reference();
    const std::vector<int> refSectors = sectorsOf(ref.times);
    int theoretical = 0, combined = 0, beaten = 0;
    for (int v : mine) theoretical += v;
    // (Against your own best run there is nothing to combine: its sectors are already among yours.)
    const bool comparable = !mine.empty() && mine.size() == refSectors.size() && strcmp(ref.label, "best") != 0;
    for (size_t i = 0; comparable && i < mine.size(); i++) {
        combined += std::min(mine[i], refSectors[i]);
        beaten += mine[i] < refSectors[i] ? 1 : 0;
    }
    if (ImGui::BeginTable("numbers", 2, ImGuiTableFlags_SizingStretchProp)) {
        snprintf(a, sizeof(a), "%d", g.attempts);
        row("Attempts", "Runs started on this map in this session", a, nullptr);
        snprintf(a, sizeof(a), "%zu", g.finishes.size());
        row("Finished", "Runs that reached the finish in this session", a, nullptr);
        if (!g.finishes.empty()) {
            timeText(a, sizeof(a), *std::min_element(g.finishes.begin(), g.finishes.end()));
            row("Best", "Your fastest finish in this session", a, nullptr);
            timeText(a, sizeof(a), median(g.finishes));
            row("Median", "The middle of your finish times in this session", a, nullptr);
            timeText(a, sizeof(a), g.finishes.back());
            row("Last", "Your last finish time", a, nullptr);
        }
        snprintf(a, sizeof(a), "%d", g.lastFinished.cps.empty() ? g.run.respawns : g.lastFinished.respawns);
        row("Respawns", "Respawns in your last finished run (or in this one before a finish)", a, nullptr);
        if (g.sectorTimes.size() >= 2) {
            // How much your sector times vary over this session's finished runs.
            double spread = 0.0;
            int sectors = 0;
            for (size_t i = 0; i < g.sectorTimes[0].size(); i++) {
                double sum = 0.0, square = 0.0;
                int n = 0;
                for (const std::vector<int>& run : g.sectorTimes) {
                    if (i >= run.size()) continue;
                    sum += run[i];
                    square += static_cast<double>(run[i]) * run[i];
                    n++;
                }
                if (n < 2) continue;
                const double mean = sum / n;
                spread += sqrt(std::max(0.0, square / n - mean * mean));
                sectors++;
            }
            if (sectors) {
                snprintf(a, sizeof(a), "%.3f s", spread / sectors / 1000.0);
                row("Spread", "How much your time in a sector varies between runs, on average", a, nullptr);
            }
        }
        if (!mine.empty()) {
            timeText(a, sizeof(a), theoretical);
            row("Your theoretical best", "Your best sectors added up: the time you could reach.", a, nullptr);
        }
        if (comparable) {
            timeText(a, sizeof(a), combined);
            snprintf(b, sizeof(b), "%s (%d of %zu yours)", a, beaten, mine.size());
            const ImVec4 blue = deltaColour(-1);
            row("Best combined", "Per sector the faster of yours and the reference's, added up. Yours: sectors where you beat the reference.", b,
                beaten ? &blue : nullptr);
        }
        ImGui::EndTable();
    }
    if (g.finishes.size() >= 2) {
        std::vector<float> values;
        for (int v : g.finishes) values.push_back(static_cast<float>(v));
        const auto [lo, hi] = std::minmax_element(values.begin(), values.end());
        ImGui::PlotLines("##times", values.data(), static_cast<int>(values.size()), 0, nullptr, *lo - 100.0f, *hi + 100.0f, ImVec2(-1.0f, 28.0f * k));
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Your finish times in this session, oldest on the left (lower is faster)");
    }
    // The last finished run, sector by sector.
    const Run& run = g.lastFinished;
    if (!run.cps.empty()) {
        if (look.stadium()) heading(look, "Last run, sector by sector", panelPx);
        else ImGui::TextDisabled("Last run, sector by sector");
        if (ImGui::BeginTable("sectors", 5, ImGuiTableFlags_SizingStretchProp)) {
            if (look.stadium()) {
                static const float kSectorWeights[] = {1.3f, 1.15f, 1.25f, 0.75f, 0.75f}; // monospaced digits are wide
                for (int c = 0; c < 5; c++) ImGui::TableSetupColumn(nullptr, ImGuiTableColumnFlags_WidthStretch, kSectorWeights[c]);
            }
            // Short heads: the column is narrow in a minimap-wide panel ("Top km/h" was cut off).
            static const char* const kNames[] = {"Sector", "Time", "vs best", "Top", "Avg"};
            static const char* const kTips[] = {"From one checkpoint to the next", "Your time in this sector",
                                                "Against your best time in this sector (plus: slower)", "Your top speed in this sector, km/h",
                                                "Your average speed in this sector, km/h"};
            ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
            if (themed && !look.stadium()) fontBegin(look.label, panelPx);
            for (int c = 0; c < 5; c++) {
                ImGui::TableNextColumn();
                head(look, kNames[c], c > 0);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", kTips[c]);
            }
            if (themed && !look.stadium()) fontEnd(panelPx);
            for (size_t i = 0; i < run.cps.size() && i < kMaxRows; i++) {
                const int sector = run.cps[i].time - (i ? run.cps[i - 1].time : 0);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                const bool finishRow = i + 1 == run.cps.size();
                if (finishRow) snprintf(a, sizeof(a), "Finish");
                else snprintf(a, sizeof(a), "%zu", i + 1);
                put(look, a, look.stadium() ? 2 : 1, finishRow ? look.behind : look.ahead, false);
                ImGui::TableNextColumn();
                timeText(a, sizeof(a), sector);
                put(look, a, 0, ImVec4(), true);
                ImGui::TableNextColumn();
                if (i < mine.size()) {
                    deltaText(a, sizeof(a), sector - mine[i]);
                    put(look, a, 2, deltaColour(sector - mine[i]), true);
                }
                const SectorSpeed sp = i < run.sectors.size() ? run.sectors[i] : SectorSpeed();
                ImGui::TableNextColumn();
                if (sp.seconds > 0.0f) {
                    snprintf(a, sizeof(a), "%.0f", sp.top * 3.6f);
                    put(look, a, 0, ImVec4(), true);
                }
                ImGui::TableNextColumn();
                if (sp.seconds > 0.0f) {
                    snprintf(a, sizeof(a), "%.0f", sp.sum / sp.seconds * 3.6f);
                    put(look, a, 0, ImVec4(), true);
                }
            }
            ImGui::EndTable();
        }
    }
    ImGui::SetWindowFontScale(1.0f);
    s_place.end();
    shownPos = ImGui::GetWindowPos();
    shownSize = ImGui::GetWindowSize();
    ImGui::End();
}

} // namespace

ImVec2 g_panelPos, g_panelSize; // the split panel's last place on screen (the log)

// Frame-to-frame changes of a panel's place and size (the log once a minute).
struct PanelChanges {
    unsigned frames = 0, moved = 0, resized = 0;
    float minHeight = 0.0f, maxHeight = 0.0f, minWidth = 0.0f, maxWidth = 0.0f;
    bool have = false;
    ImVec2 pos, size;
    void note(ImVec2 p, ImVec2 s) {
        if (have && frames) {
            if (fabsf(p.x - pos.x) > 0.5f || fabsf(p.y - pos.y) > 0.5f) moved++;
            if (fabsf(s.x - size.x) > 0.5f || fabsf(s.y - size.y) > 0.5f) resized++;
        }
        if (!frames) minHeight = maxHeight = s.y, minWidth = maxWidth = s.x;
        minHeight = std::min(minHeight, s.y), maxHeight = std::max(maxHeight, s.y);
        minWidth = std::min(minWidth, s.x), maxWidth = std::max(maxWidth, s.x);
        frames++;
        have = true;
        pos = p, size = s;
    }
    void describe(std::string& out, const char* name) const {
        char text[200];
        if (!frames) snprintf(text, sizeof(text), "%s not drawn", name);
        else
            snprintf(text, sizeof(text), "%s drawn in %u frames, moved in %u, resized in %u (%.0f..%.0f px wide, %.0f..%.0f px high)", name, frames, moved,
                     resized, minWidth, maxWidth, minHeight, maxHeight);
        out += text;
    }
};
PanelChanges g_splitChanges, g_sessionChanges;

// wanted() and its parts frame by frame (an owner's test 2026-12-09: the panel flickers while driving on Original).
struct WantedChanges {
    enum Part { Setting, Map, Times, Cps, Recent, Parts };
    unsigned frames = 0, shown = 0, flips = 0;
    unsigned byPart[Parts] = {};  // flips with this part changed since the frame before
    unsigned raceFrames = 0;      // frames with a race running (engine::raceKind)
    unsigned offInRace[Parts] = {}; // ... without the panel: the setting off, no map, the times not read (no checkpoint yet, none read for 1 s)
    bool have = false, last = false;
    bool parts[Parts] = {};
};
WantedChanges g_wanted;

std::string describePanel() {
    char text[96];
    snprintf(text, sizeof(text), "%.0f, %.0f, %.0f x %.0f", g_panelPos.x, g_panelPos.y, g_panelSize.x, g_panelSize.y);
    return text;
}

void noteWanted() {
    WantedChanges& w = g_wanted;
    const bool parts[WantedChanges::Parts] = {settings().splits, g.map != nullptr, g.timesValid, !g.run.cps.empty(),
                                              g.validTick && GetTickCount() - g.validTick < 1000};
    const bool now = parts[0] && parts[1] && (parts[2] || parts[3] || parts[4]);
    w.frames++;
    w.shown += now;
    if (w.have && now != w.last) {
        w.flips++;
        for (int i = 0; i < WantedChanges::Parts; i++) w.byPart[i] += parts[i] != w.parts[i];
    }
    const engine::RaceKind race = engine::raceKind();
    if (race != engine::RaceKind::None && race != engine::RaceKind::Unknown) {
        w.raceFrames++;
        if (!now) {
            if (!parts[0]) w.offInRace[WantedChanges::Setting]++;
            else if (!parts[1]) w.offInRace[WantedChanges::Map]++;
            else w.offInRace[WantedChanges::Times]++;
        }
    }
    w.have = true;
    w.last = now;
    memcpy(w.parts, parts, sizeof(parts));
}

std::string takePanelChanges() {
    std::string out = "misc: split panels, the last 60 s: ";
    WantedChanges& w = g_wanted;
    char wantedText[400];
    snprintf(wantedText, sizeof(wantedText),
             "wanted in %u of %u frames, changed %u times (with the setting changed %u, the map %u, the race times read %u, a checkpoint "
             "passed %u, a read within 1 s %u); a race ran in %u frames, without the panel in %u of them (setting off %u, no map %u, the "
             "race times not read for 1 s and no checkpoint yet %u); ",
             w.shown, w.frames, w.flips, w.byPart[0], w.byPart[1], w.byPart[2], w.byPart[3], w.byPart[4], w.raceFrames,
             w.offInRace[0] + w.offInRace[1] + w.offInRace[2], w.offInRace[0], w.offInRace[1], w.offInRace[2]);
    out += wantedText;
    const bool wantedAny = w.flips || w.raceFrames;
    const bool have = w.have, last = w.last;
    bool lastParts[WantedChanges::Parts];
    memcpy(lastParts, w.parts, sizeof(lastParts));
    w = WantedChanges();
    w.have = have, w.last = last; // the next minute's first frame compares with this one's last
    memcpy(w.parts, lastParts, sizeof(lastParts));
    g_splitChanges.describe(out, "split panel");
    out += "; ";
    g_sessionChanges.describe(out, "session panel");
    char text[96];
    snprintf(text, sizeof(text), "; settings changed by a drag of mine %u times", g_panelWrites);
    out += text;
    const bool any = g_splitChanges.frames || g_sessionChanges.frames || wantedAny;
    g_splitChanges.frames = g_sessionChanges.frames = 0;
    g_splitChanges.moved = g_splitChanges.resized = g_sessionChanges.moved = g_sessionChanges.resized = 0;
    g_panelWrites = 0;
    return any ? out : std::string();
}

bool draw(const Frame& frame) {
    ImVec2 pos, size;
    drawSplitPanel(frame, pos, size);
    g_panelPos = pos, g_panelSize = size;
    g_splitChanges.note(pos, size);
    if (!settings().session || (g.attempts == 0 && g.finishes.empty())) {
        g_sessionChanges.have = false;
        return false;
    }
    ImVec2 sessionPos, sessionSize;
    drawSessionPanel(frame, ImVec2(pos.x, pos.y + size.y), size.x, sessionPos, sessionSize);
    g_sessionChanges.note(sessionPos, sessionSize);
    return true;
}

void drawPage() {
    Settings& s = settings();
    bool changed = false;
    static const char* const kCompare[] = {"Record (TMX, auto)", "Ghost in the race", "My best", "Replay file"};
    if (engine::legacy()) {
        ImGui::TextDisabled("Compare with: my best");
    } else {
        changed |= ImGui::Combo("Compare with", &s.splitCompare, kCompare, 4);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Record: the map's world record from TMX, downloaded once per map.\n"
                              "Ghost: the fastest ghost you race against.\nWithout one: your best.");
        }
    }
    if (g.uid.empty()) {
        ImGui::TextDisabled("Open a map.");
        if (changed) settingsChanged();
        return;
    }
    char text[64];
    if (g.best.empty()) {
        ImGui::TextDisabled("My best: none yet");
    } else {
        timeText(text, sizeof(text), g.best.back());
        ImGui::TextDisabled("My best: %s", text);
        ImGui::SameLine();
        if (ImGui::SmallButton("Delete")) {
            g.best.clear();
            g.bestSpeeds.clear();
            DeleteFileW(bestFile(g.uid).c_str());
        }
    }
    const tmx::Status t = tmx::status();
    if (compareMode() == kCompareRecord) {
        if (!g.record.checkpoints.empty()) ImGui::TextDisabled("Record: %s", g.recordNote.c_str());
        else if (!g.recordNote.empty()) ImGui::TextDisabled("Record: %s", g.recordNote.c_str()); // downloaded, but not readable
        else if (tmx::knownMissing(g.uid)) ImGui::TextDisabled("Record: not on TMX");
        else if (t.uid == g.uid && !t.message.empty()) ImGui::TextDisabled("Record: %s", t.message.c_str());
    }
    if (compareMode() == kCompareReplay) {
        if (!g.fileNote.empty()) ImGui::TextDisabled("Replay: %s", g.fileNote.c_str());
        // Your replays of this map.
        if (!g_scanned) startScan();
        std::vector<ReplayFile> mine;
        {
            std::lock_guard<std::mutex> lock(g_listLock);
            for (const ReplayFile& f : g_list) {
                if (f.uid == g.uid) mine.push_back(f);
            }
        }
        std::sort(mine.begin(), mine.end(), [](const ReplayFile& a, const ReplayFile& b) { return a.time < b.time; });
        if (g_scanning) ImGui::TextDisabled("Searching...");
        else ImGui::TextDisabled("%zu replays of this map", mine.size());
        ImGui::SameLine();
        if (!g_scanning && ImGui::SmallButton("Reload")) {
            g_scanned = false;
            g_jobUid.clear(); // your replays' sectors are read again too
            startScan();
        }
        if (!mine.empty() && ImGui::BeginListBox("##replays", ImVec2(-1.0f, std::min<float>(static_cast<float>(mine.size()), 6.0f) *
                                                                              ImGui::GetTextLineHeightWithSpacing() + 6.0f))) {
            for (const ReplayFile& f : mine) {
                timeText(text, sizeof(text), f.time);
                const size_t slash = f.path.find_last_of(L"\\/");
                const std::string name = utf8(slash == std::wstring::npos ? f.path : f.path.substr(slash + 1));
                char line[300];
                snprintf(line, sizeof(line), "%s  %s##%s", text, f.driver.empty() ? name.c_str() : f.driver.c_str(), name.c_str());
                if (ImGui::Selectable(line, f.path == g.filePath)) loadReplay(f.path, false);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", name.c_str());
            }
            ImGui::EndListBox();
        }
    }
    if (changed) settingsChanged();
}

#ifdef TMVS_OVERLAY_PREVIEW
// The development preview's race (tools/menupreview.cpp --overlay): a map with seven checkpoints and the finish, your best
// run, and either a run under way (four checkpoints passed) or a finished one, with a session of a few runs.
void previewState(bool finished) {
    static const int kBest[] = {9412, 21870, 33105, 47690, 58320, 71004, 83512, 95240};
    static const int kRun[] = {9627, 21762, 33455, 47402, 58811, 70664, 83890, 95612};
    g = State();
    g.map = &g;
    g.uid = "preview";
    g.best.assign(kBest, kBest + 8);
    for (int i = 0; i < 8; i++) g.bestSpeeds.push_back((38.0f + 3.0f * i) / 1.0f);
    g.bestSectors = sectorsOf(g.best);
    g.bestSectors[2] -= 140;
    g.bestSectors[5] -= 90;
    g.timesValid = true;
    g.validTick = GetTickCount();
    const int passed = finished ? 8 : 4;
    Run& run = g.run;
    run.started = true;
    run.finished = finished;
    run.respawns = finished ? 0 : 1;
    for (int i = 0; i < passed; i++) {
        Checkpoint cp;
        cp.time = kRun[i];
        cp.speed = (37.0f + 3.2f * i) + (i % 3 == 1 ? -1.4f : 0.9f);
        run.cps.push_back(cp);
        SectorSpeed sp;
        sp.top = cp.speed + 6.0f;
        sp.seconds = 10.0f;
        sp.sum = (cp.speed + 2.0f) * sp.seconds;
        run.sectors.push_back(sp);
    }
    g.times.started = true;
    g.times.finished = finished;
    g.times.passed = passed;
    g.times.time = finished ? kRun[7] : 55100;
    g.haveDelta = true;
    g.delta = kRun[passed - 1] - kBest[passed - 1];
    g.deltaIndex = passed - 1;
    g.haveSpeedDelta = true;
    g.speedDelta = (run.cps[passed - 1].speed - g.bestSpeeds[passed - 1]) * 3.6f;
    g.attempts = 12;
    g.finishes = {96210, 95902, 95612, 97344};
    g.sectorTimes = {sectorsOf(std::vector<int>(kRun, kRun + 8)), sectorsOf(std::vector<int>(kBest, kBest + 8))};
    g.lastFinished = run;
    if (!finished) {
        // The last finished run of this session, for the Session panel.
        g.lastFinished = Run();
        for (int i = 0; i < 8; i++) {
            Checkpoint cp;
            cp.time = kRun[i] + 300;
            cp.speed = 40.0f + 3.0f * i;
            g.lastFinished.cps.push_back(cp);
            SectorSpeed sp;
            sp.top = cp.speed + 5.0f;
            sp.seconds = 10.0f;
            sp.sum = (cp.speed + 1.0f) * sp.seconds;
            g.lastFinished.sectors.push_back(sp);
        }
    }
    g.finishedReference = fromBest(nullptr);
    g.finishedIsBest = false;
}
#endif

} // namespace splits
} // namespace misc
} // namespace tmshaders
