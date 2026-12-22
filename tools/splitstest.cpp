// Tests the split times' best run (src/misc/splits.cpp) with a made-up race: a whole run is saved, one I saw only
// from the middle (split times switched on in it, or off and on again across a restart) is not, a lap race's next lap
// is whole, a better run's file replaces the old one instead of being written over it, and files from before read as
// ever. Exit code 0 = all passed.
#include "misc/splits.cpp"

using namespace tmshaders;

static int g_failed = 0;
#define CHECK(...) \
    do { \
        if (!(__VA_ARGS__)) { \
            printf("FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); \
            g_failed++; \
        } \
    } while (0)

namespace {
engine::RaceTimes g_race; // what the game would hold
int g_mapNow = 0;         // its address changes with the map
std::string g_uidNow;
int g_maps[8];
} // namespace

namespace tmshaders {
// The game, stood in for by the race above.
namespace engine {
bool legacy() { return true; } // no search for replays in Tracks\Replays
const void* currentMap() { return &g_maps[g_mapNow]; }
std::string currentMapUid() { return g_uidNow; }
int respawns() { return 0; }
bool carPose(CarPose&) { return false; }
bool carSpeed(float& v) {
    v = 50.0f;
    return true;
}
bool raceTimes(RaceTimes& out) {
    out = g_race;
    return true;
}
bool raceGhostTimes(std::vector<int>&, int&) { return false; }
RaceKind raceKind() { return RaceKind::Solo; }
} // namespace engine

namespace misc {
Settings& settings() {
    static Settings s;
    return s;
}
void settingsChanged() {}
float screenScale() { return 1.0f; }
float textScale() { return 1.0f; }
OverlayLook overlayLook() { return OverlayLook(); }
PanelStyle::PanelStyle(float) {}
PanelStyle::~PanelStyle() {}
void WindowPlace::before(const Frame&, ImVec2, ImVec2) {}
bool WindowPlace::after(const Frame&, ImVec2&, ImVec2&) { return false; }
void WindowPlace::end() {}
float steadyHeight(float, float measured, int&, int) { return measured; }
int windowFlags(const Frame&, bool) { return 0; }
float windowChrome(const Frame&, const char*, bool) { return 0.0f; }
std::wstring dataFolder(const wchar_t* sub) {
    const std::wstring dir = log::dataDir() + L"\\" + sub;
    CreateDirectoryW(log::dataDir().c_str(), nullptr);
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}
std::string utf8(const std::wstring& text) {
    std::string out;
    for (wchar_t c : text) out += static_cast<char>(c);
    return out;
}
std::wstring wide(const std::string& text) { return std::wstring(text.begin(), text.end()); }
namespace tmx {
std::wstring cached(const std::string&) { return std::wstring(); }
bool knownMissing(const std::string&) { return false; }
bool request(const std::string&) { return false; }
void want(const std::string&) {}
Status status() { return Status(); }
} // namespace tmx
} // namespace misc
} // namespace tmshaders

namespace {
using misc::splits::update;

std::wstring file(const char* uid) { return misc::dataFolder(L"splits") + L"\\" + misc::wide(uid) + L".txt"; }

std::string read(const std::wstring& path) {
    std::string out;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return out;
    char buffer[4096];
    const size_t n = fread(buffer, 1, sizeof(buffer), f);
    fclose(f);
    out.assign(buffer, n);
    return out;
}

void write(const std::wstring& path, const char* text) {
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) return;
    fputs(text, f);
    fclose(f);
}

// The start of a run on a track with `count` entries (its checkpoints and the finish).
void start(int count) {
    g_race = engine::RaceTimes();
    g_race.race = &g_race;
    g_race.count = count;
    for (int& t : g_race.times) t = -1;
}

void map(const char* uid, int count) {
    g_mapNow = (g_mapNow + 1) % 8;
    g_uidNow = uid;
    start(count);
    update();
}

// The game passes a checkpoint; `seen`: with the split times on.
void pass(int time, bool seen = true) {
    g_race.started = true;
    g_race.times[g_race.passed % g_race.count] = time;
    g_race.passed++;
    g_race.time = time + 5;
    if (seen) update();
}

void finish(int time) {
    g_race.times[g_race.passed % g_race.count] = time;
    g_race.passed++;
    g_race.time = time;
    g_race.finished = true;
    update();
}

void restart(int count) {
    start(count);
    update();
}

bool finishIsBest() {
    int time = 0;
    bool best = false;
    return misc::splits::takeFinish(time, best) && best;
}
} // namespace

int main() {
    const char* const kUids[] = {"SplitsA", "SplitsB", "SplitsC", "SplitsD", "SplitsLaps", "SplitsOld"};
    for (const char* uid : kUids) DeleteFileW(file(uid).c_str());
    misc::settings().splits = true;

    // A whole run is your best, with the file as it always was (its lines end with CR LF).
    map("SplitsA", 3);
    pass(10000);
    pass(20000);
    finish(30000);
    CHECK(finishIsBest());
    CHECK(read(file("SplitsA")) == "10000 20000 30000\r\n1800 1800 1800\r\n10000 10000 10000\r\n");

    // A better one replaces the file: its other name still has the old one whole.
    const std::wstring link = file("SplitsA") + L".link";
    DeleteFileW(link.c_str());
    CHECK(CreateHardLinkW(link.c_str(), file("SplitsA").c_str(), nullptr));
    restart(3);
    pass(9000);
    pass(19000);
    finish(29000);
    CHECK(finishIsBest());
    CHECK(read(file("SplitsA")).rfind("9000 19000 29000\r\n", 0) == 0);
    CHECK(read(link).rfind("10000 20000 30000\r\n", 0) == 0);
    CHECK(GetFileAttributesW((file("SplitsA") + L".tmp").c_str()) == INVALID_FILE_ATTRIBUTES);
    DeleteFileW(link.c_str());

    // Split times switched on in the run: no best run, no sectors, nothing saved. The next whole run is.
    map("SplitsB", 4);
    restart(4);
    misc::splits::g = misc::splits::State(); // as at the game's start, the split times off
    g_race.started = true;
    pass(3000, false);
    pass(6000, false);
    update();
    pass(9000);
    finish(12000);
    CHECK(!finishIsBest());
    CHECK(read(file("SplitsB")).empty());
    CHECK(misc::splits::g.best.empty() && misc::splits::g.bestSectors.empty() && misc::splits::g.sectorTimes.empty());
    CHECK(misc::splits::g.finishes.size() == 1);
    restart(4);
    pass(4000);
    pass(7000);
    pass(10000);
    finish(13000);
    CHECK(finishIsBest());
    CHECK(read(file("SplitsB")).rfind("4000 7000 10000 13000\r\n", 0) == 0);

    // Off in a run, on again in the next one with more checkpoints passed: not one run of two halves.
    map("SplitsC", 5);
    pass(5000);
    pass(9000);
    start(5);
    pass(4000, false);
    pass(8000, false);
    pass(12000, false);
    Sleep(1100);
    update();
    CHECK(misc::splits::g.run.cps.empty());
    pass(14000);
    finish(16000);
    CHECK(!finishIsBest());
    CHECK(read(file("SplitsC")).empty());

    // Away for a moment in the same run (a long hitch, or off and on between two checkpoints): still whole.
    map("SplitsD", 3);
    pass(5000);
    Sleep(1100);
    pass(9000);
    finish(12000);
    CHECK(finishIsBest());
    CHECK(read(file("SplitsD")).rfind("5000 9000 12000\r\n", 0) == 0);

    // Lap times: the clock starts again with the lap, the count goes on. The second lap is whole.
    map("SplitsLaps", 2);
    pass(20000);
    pass(40000);
    g_race.time = 100;
    update();
    CHECK(misc::splits::g.run.cps.empty() && misc::splits::g.run.skipped == 0);
    pass(19000);
    finish(38000);
    CHECK(finishIsBest());
    CHECK(read(file("SplitsLaps")).rfind("19000 38000\r\n", 0) == 0);

    // A file from an older version (one line, or all three) reads as before.
    write(file("SplitsOld"), "11000 22000 33000\n");
    map("SplitsOld", 3);
    CHECK(misc::splits::g.best == std::vector<int>({11000, 22000, 33000}));
    CHECK(misc::splits::g.bestSpeeds == std::vector<float>(3, -1.0f));
    write(file("SplitsOld"), "11000 22000 33000\r\n1800 -1 900\r\n10500 11000 11000\r\n");
    map("SplitsOld", 3);
    CHECK(misc::splits::g.best.size() == 3 && misc::splits::g.bestSpeeds[0] == 50.0f && misc::splits::g.bestSpeeds[1] == -1.0f);
    CHECK(misc::splits::g.bestSectors == std::vector<int>({10500, 11000, 11000}));

    for (const char* uid : kUids) DeleteFileW(file(uid).c_str());
    printf("%s (%d failed)\n", g_failed ? "FAILED" : "all passed", g_failed);
    return g_failed ? 1 : 0;
}
