// tmvs_smoothreplay: a smooth copy of a TrackMania Forever replay (one car sample every 10 ms instead
// of 100 ms) for slow motion and high frame rate video. 64-bit: the physics come from ForeverValidator
// through fv_shim.dll (a 64-bit build, loaded at run time, not shipped with TMVS).
//
//   tmvs_smoothreplay <replay> [--packs <TMUF Packs folder>] [--fv <fv_shim.dll>] [--out-dir <folder>]
//                     [--report] [--dry-run]
//   tmvs_smoothreplay --check <copy> [--original <replay>] [--packs ...] [--fv ...]
//
// The run is simulated from the replay's inputs; when the simulated finish is not the replay's race
// time, nothing is written. The copy: "<name> (TMVS smooth).Replay.Gbx" beside the original (or in
// --out-dir), never over an existing file. It has no input events and says validable="0": it cannot
// be validated, it is only a ghost to watch (docs/engine-video-export.md, "Smooth replay copies").
// The last line of the output is the result ("OK: ..." or "ERROR: ..."), for the TMVS menu.
//
// Exit codes: 0 written (or checked), 1 refused or failed, 2 bad arguments, 77 a test input missing.
#include "misc/replay.h"
#include "misc/smoothghost.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace tmshaders::misc;
using namespace tmshaders::misc::smooth;

namespace {

// --- fv_shim (ABI 8), declared here from its documented layout; the sizes are checked at load ----

struct FvOpenOptions {
    const char* packs;
    const uint8_t* bytes;
    size_t size;
    const char* name;
    uint32_t backend;   // 1: optimised CPU
    uint32_t canonical; // 0: the replay as recorded
    uint32_t horizon;
    uint32_t tick;      // 0: 10 ms
};
struct FvInputEvent {
    int32_t time;
    uint8_t action, kind, switchState, reserved;
    int32_t analog;
};
struct FvCarState {
    float rotation[4], position[3], linear[3], angular[3], force[3], torque[3], local[3], cameraUp[3];
    float signedSpeed, turbo, cameraFlight, rpm, turningRate, turboBoost;
    int32_t gear;
    uint32_t turboType;
    uint16_t surface[4];
    uint8_t contact[4], hasSurface[4], sliding[4];
    uint8_t burning, gearChanged, freeWheeling, lateralContact, anySliding, reserved[3];
};
struct FvStateView {
    uint64_t tick, time, duration;
    FvCarState car;
    float accelerate, brake, steering;
    uint32_t checkpoints, checkpointsTotal, laps, lapsTotal, respawns, finishTime, stunts, acceptedEvents;
    uint8_t completed, hasFinishTime, hasFinishEstimate, hasStunts, environment, vehicle, reserved[2];
    uint64_t finishLower, finishUpper, finishEstimate;
};
struct FvWheels {
    float damper[4], rest, slipRatio[4], slipSpeed[4], bodySide, bodyForward;
};
static_assert(sizeof(void*) == 8, "fv_shim.dll is 64-bit: build this tool for x64");

struct Fv {
    HMODULE dll = nullptr;
    uint32_t(__cdecl* abi)() = nullptr;
    size_t(__cdecl* structSize)(uint32_t) = nullptr;
    const char*(__cdecl* lastError)() = nullptr;
    int32_t(__cdecl* open)(const FvOpenOptions*, void**, FvStateView*) = nullptr;
    void(__cdecl* release)(void*) = nullptr;
    int32_t(__cdecl* advance)(void*, uint32_t, FvStateView*) = nullptr;
    int32_t(__cdecl* wheels)(const void*, FvWheels*) = nullptr;
    int32_t(__cdecl* inputs)(const void*, FvInputEvent*, size_t, size_t*) = nullptr;
    std::string error() const {
        const char* e = lastError ? lastError() : nullptr;
        return e && *e ? e : "unknown error";
    }
};

std::wstring widen(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}
std::string narrow(const std::wstring& w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr);
    return s;
}
bool exists(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::string g_result;
void say(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
    fflush(stdout);
}
int fail(const std::string& why, int code = 1) {
    say("ERROR: %s\n", why.c_str());
    return code;
}

bool loadFv(const std::wstring& path, Fv& fv, std::string& error) {
    // Its libcrypto and zlib sit beside it.
    fv.dll = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!fv.dll) return error = "cannot load " + narrow(path) + " (error " + std::to_string(GetLastError()) + ")", false;
    const auto get = [&](auto& fn, const char* name) {
        fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(reinterpret_cast<void*>(GetProcAddress(fv.dll, name)));
        return fn != nullptr;
    };
    if (!get(fv.abi, "fv_abi_version") || !get(fv.structSize, "fv_struct_size") || !get(fv.lastError, "fv_last_error") ||
        !get(fv.open, "fv_sandbox_open") || !get(fv.release, "fv_sandbox_free") || !get(fv.advance, "fv_sandbox_advance") ||
        !get(fv.wheels, "fv_sandbox_read_wheels") || !get(fv.inputs, "fv_sandbox_read_inputs"))
        return error = "fv_shim.dll misses functions this tool needs", false;
    if (fv.abi() != 8) return error = "fv_shim.dll ABI " + std::to_string(fv.abi()) + ", this tool knows 8", false;
    const size_t want[4] = {sizeof(FvOpenOptions), sizeof(FvInputEvent), sizeof(FvCarState), sizeof(FvStateView)};
    for (uint32_t i = 0; i < 4; i++) {
        if (fv.structSize(i) != want[i])
            return error = "fv_shim.dll structure " + std::to_string(i) + " is " + std::to_string(fv.structSize(i)) + " bytes, expected " +
                           std::to_string(want[i]),
                   false;
    }
    return true;
}

std::wstring defaultFv() {
    wchar_t buf[MAX_PATH] = {};
    // Beside this tool first (a copy with its DLLs), then the ForeverValidator build folder.
    if (GetModuleFileNameW(nullptr, buf, MAX_PATH)) {
        std::wstring p = buf;
        p = p.substr(0, p.find_last_of(L"\\/") + 1) + L"fv_shim.dll";
        if (exists(p)) return p;
    }
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    if (n && n < MAX_PATH) return std::wstring(buf) + L"\\tmnf-fv-build\\dist\\fv_shim.dll";
    return L"fv_shim.dll";
}

std::wstring defaultPacks() {
    // ForeverValidator wants the packs of a complete United Forever install.
    const wchar_t* tries[] = {L"C:\\Program Files (x86)\\TmUnitedForever\\Packs", L"C:\\Program Files\\TmUnitedForever\\Packs",
                              L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\TrackMania United\\Packs"};
    for (const wchar_t* p : tries)
        if (exists(p)) return p;
    return tries[0];
}

bool readAll(const std::wstring& path, std::vector<uint8_t>& out) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > (256L << 20)) {
        fclose(f);
        return false;
    }
    out.resize(static_cast<size_t>(n));
    const bool ok = fread(out.data(), 1, out.size(), f) == out.size();
    fclose(f);
    return ok;
}

// A new file only: never over an existing one.
bool writeNew(const std::wstring& path, const std::vector<uint8_t>& data, std::string& error) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return error = "cannot create " + narrow(path) + " (error " + std::to_string(GetLastError()) + ")", false;
    DWORD written = 0;
    const bool ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) && written == data.size();
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(path.c_str());
        return error = "cannot write " + narrow(path), false;
    }
    return true;
}

// v rotated by the quaternion q (x, y, z, w).
void rotate(const float q[4], const double v[3], double out[3]) {
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    const double tx = 2 * (y * v[2] - z * v[1]), ty = 2 * (z * v[0] - x * v[2]), tz = 2 * (x * v[1] - y * v[0]);
    out[0] = v[0] + w * tx + (y * tz - z * ty);
    out[1] = v[1] + w * ty + (z * tx - x * tz);
    out[2] = v[2] + w * tz + (x * ty - y * tx);
}
float along(const FvCarState& c, int axis) {
    double e[3] = {0, 0, 0}, d[3];
    e[axis] = 1.0;
    rotate(c.rotation, e, d);
    return static_cast<float>(c.linear[0] * d[0] + c.linear[1] * d[1] + c.linear[2] * d[2]);
}

CarState carState(const FvStateView& v, const FvWheels* w) {
    const FvCarState& c = v.car;
    CarState s;
    memcpy(s.position, c.position, sizeof(s.position));
    memcpy(s.rotation, c.rotation, sizeof(s.rotation));
    memcpy(s.linearSpeed, c.linear, sizeof(s.linearSpeed));
    memcpy(s.angularSpeed, c.angular, sizeof(s.angularSpeed));
    s.forwardSpeed = along(c, 2);
    s.sideSpeed = along(c, 0);
    s.rpm = c.rpm;
    s.steer = v.steering;
    s.gas = v.accelerate;
    s.brake = v.brake;
    s.turbo = c.turbo > 0.0f;
    for (int i = 0; i < 4; i++) {
        s.contact[i] = c.contact[i];
        s.sliding[i] = c.sliding[i];
        s.surface[i] = c.surface[i];
        if (w) s.damper[i] = w->damper[i];
    }
    s.hasDamper = w != nullptr;
    return s;
}

struct Simulation {
    std::map<int, CarState> states; // race time (ms) -> the car after that tick
    int finish = -1;                // the tick the race completed
    std::vector<FvInputEvent> inputs;
};

bool simulate(const Fv& fv, const std::string& packs, const std::vector<uint8_t>& file, const std::string& name, Simulation& out,
              std::string& error) {
    FvOpenOptions o = {packs.c_str(), file.data(), file.size(), name.c_str(), 1, 0, 0, 0};
    void* sb = nullptr;
    FvStateView v = {};
    if (fv.open(&o, &sb, &v) != 0) return error = "ForeverValidator cannot load the replay: " + fv.error(), false;
    size_t count = 0;
    std::vector<FvInputEvent> events(100000);
    if (fv.inputs(sb, events.data(), events.size(), &count) == 0) {
        events.resize(count);
        out.inputs = events;
    }
    FvWheels w = {};
    out.states[static_cast<int>(v.time)] = carState(v, fv.wheels(sb, &w) == 0 ? &w : nullptr);
    while (fv.advance(sb, 1, &v) == 0) {
        out.states[static_cast<int>(v.time)] = carState(v, fv.wheels(sb, &w) == 0 ? &w : nullptr);
        if (v.completed && out.finish < 0) out.finish = static_cast<int>(v.time);
    }
    fv.release(sb);
    return true;
}

struct Options {
    std::wstring replay, packs, fv, outDir, check, original;
    bool report = false, dryRun = false;
};

// The copy read back: the same race, period 10, no inputs; ForeverValidator refuses it or finds nothing to run.
int checkCopy(const Fv& fv, const std::string& packs, const std::wstring& copy, const std::wstring& original) {
    std::vector<uint8_t> file;
    if (!readAll(copy, file)) return fail("cannot read " + narrow(copy));
    std::string error;
    ReplayParts parts;
    if (!parseReplay(file, parts, error)) return fail("the copy does not parse: " + error);
    Replay info;
    if (!tmshaders::misc::parseReplay(file, true, info, error)) return fail("TMVS's replay reader rejects the copy: " + error);
    say("copy: race time %d ms, %zu samples every %u ms, %u input events, TMVS reader: period %d, %zu speeds\n", parts.raceTime,
        parts.samples.size(), parts.head[3], parts.eventCount, info.samplePeriod, info.speeds.size());
    bool ok = parts.eventCount == 0 && info.samplePeriod == static_cast<int>(parts.head[3]) && info.speeds.size() == parts.samples.size();
    const std::string head(reinterpret_cast<const char*>(file.data()), std::min<size_t>(file.size(), 4096));
    if (head.find("validable=\"1\"") != std::string::npos) {
        say("copy still says validable=\"1\"\n");
        ok = false;
    }
    if (!original.empty()) {
        std::vector<uint8_t> o;
        ReplayParts op;
        if (!readAll(original, o) || !parseReplay(o, op, error)) return fail("cannot read the original: " + error);
        const int period = static_cast<int>(parts.head[3]), step = static_cast<int>(op.head[3]) / std::max(1, period);
        size_t same = 0, total = 0;
        for (size_t k = 0; k < op.samples.size(); k++) {
            const size_t j = k * static_cast<size_t>(step);
            if (j >= parts.samples.size()) break;
            total++;
            same += memcmp(op.samples[k].b, parts.samples[j].b, kSampleSize) == 0;
        }
        say("original samples kept byte for byte at their times: %zu of %zu\n", same, total);
        ok = ok && same == total && parts.raceTime == op.raceTime && parts.mapUid == op.mapUid;
    }
    // ForeverValidator: the copy must not be a run it can check.
    FvOpenOptions opts = {packs.c_str(), file.data(), file.size(), "copy", 1, 0, 0, 0};
    void* sb = nullptr;
    FvStateView v = {};
    if (fv.open(&opts, &sb, &v) != 0) {
        say("ForeverValidator refuses the copy: %s\n", fv.error().c_str());
    } else {
        size_t count = 0;
        FvInputEvent e[8];
        fv.inputs(sb, e, 8, &count);
        int ticks = 0;
        bool completed = false;
        while (fv.advance(sb, 1, &v) == 0 && ticks < 1000000) {
            ticks++;
            completed = completed || v.completed;
        }
        fv.release(sb);
        say("ForeverValidator opens the copy: %zu input events, %d ticks, finish %s\n", count, ticks, completed ? "REACHED" : "not reached");
        if (count != 0 || completed) ok = false;
    }
    if (!ok) return fail("the copy is not what it should be");
    say("OK: copy checked (%zu samples every %u ms, no inputs, not a validable run)\n", parts.samples.size(), parts.head[3]);
    return 0;
}

int run(const Options& opt) {
    Fv fv;
    std::string error;
    const std::wstring fvPath = opt.fv.empty() ? defaultFv() : opt.fv;
    if (!loadFv(fvPath, fv, error)) return fail(error);
    const std::string packs = narrow(opt.packs.empty() ? defaultPacks() : opt.packs);
    if (!opt.check.empty()) return checkCopy(fv, packs, opt.check, opt.original);

    std::vector<uint8_t> file;
    if (!readAll(opt.replay, file)) return fail("cannot read " + narrow(opt.replay));
    ReplayParts parts;
    if (!parseReplay(file, parts, error)) return fail(error);
    const int period = static_cast<int>(parts.head[3]);
    say("replay: map %s, race time %d ms, %zu samples every %d ms, %u input events\n", parts.mapUid.c_str(), parts.raceTime,
        parts.samples.size(), period, parts.eventCount);
    if (period <= 10) return fail("this replay already has a sample every " + std::to_string(period) + " ms");
    if (period % 10) return fail("sample period " + std::to_string(period) + " ms is not a multiple of the 10 ms tick");

    Simulation sim;
    if (!simulate(fv, packs, file, "replay", sim, error)) return fail(error);
    say("simulation: %zu ticks, finish at %d ms\n", sim.states.size(), sim.finish);
    if (sim.finish < 0) return fail("the simulated run does not finish (not a finished run, or a map or game version ForeverValidator does not know)");
    if (sim.finish != parts.raceTime)
        return fail("the simulated finish (" + std::to_string(sim.finish) + " ms) is not the replay's race time (" +
                    std::to_string(parts.raceTime) + " ms): nothing written");

    // The game's sample k is the car after the tick at 100 k - 10 ms (k = 0: the start); dense sample
    // j the car after 10 j - 10.
    const auto stateTime = [](int ghostMs) { return ghostMs > 0 ? ghostMs - 10 : 0; };
    const std::vector<Field>& list = fields();
    std::vector<size_t> same(list.size(), 0);
    size_t compared = 0;
    double maxPositionError = 0.0;
    for (size_t k = 1; k < parts.samples.size(); k++) {
        const int t = stateTime(static_cast<int>(k) * period);
        if (t > sim.finish) break;
        auto it = sim.states.find(t);
        if (it == sim.states.end()) continue;
        Sample s = parts.samples[k];
        encodeFromState(it->second, s);
        compared++;
        for (size_t f = 0; f < list.size(); f++) same[f] += fieldEqual(list[f], s, parts.samples[k]);
        float a[3], b[3];
        memcpy(a, s.b, 12);
        memcpy(b, parts.samples[k].b, 12);
        maxPositionError = std::max(maxPositionError, std::sqrt(double(a[0] - b[0]) * (a[0] - b[0]) + double(a[1] - b[1]) * (a[1] - b[1]) +
                                                                double(a[2] - b[2]) * (a[2] - b[2])));
    }
    if (compared == 0) return fail("no simulated tick lines up with the replay's samples");
    say("simulated vs original samples (%zu up to the finish):\n", compared);
    for (size_t f = 0; f < list.size(); f++) {
        if (opt.report || (list[f].fromSimulation && same[f] != compared))
            say("  %-22s %5zu / %zu %s\n", list[f].name, same[f], compared, list[f].fromSimulation ? "" : "(from the original samples)");
    }
    say("max position difference: %.6f m\n", maxPositionError);
    if (opt.report) {
        // How well the fields taken from the original samples interpolate: each sample from its two
        // neighbours 2 x period apart (the copy interpolates over one period, so this is the worse case).
        say("fields from the original samples, each sample interpolated from its neighbours (exact / within 2 %%):\n");
        for (const Field& field : list) {
            if (field.fromSimulation) continue;
            size_t exact = 0, close = 0, n = 0;
            for (size_t k = 1; k + 1 < parts.samples.size(); k++) {
                const Sample s = interpolate(parts.samples[k - 1], parts.samples[k + 1], 0.5f);
                const Sample& o = parts.samples[k];
                n++;
                exact += fieldEqual(field, s, o);
                int a = 0, b = 0, range = 255;
                if (field.bit) {
                    a = s.b[field.offset] & field.bit, b = o.b[field.offset] & field.bit, range = 1;
                } else if (field.size == 2) {
                    a = s.b[field.offset] | s.b[field.offset + 1] << 8, b = o.b[field.offset] | o.b[field.offset + 1] << 8, range = 65535;
                } else {
                    a = s.b[field.offset], b = o.b[field.offset];
                }
                int d = std::abs(a - b);
                if (field.size == 2 && strstr(field.name, "rotation")) d = std::min(d, 65536 - d);
                close += field.bit ? a == b : d <= range / 50;
            }
            say("  %-22s %5zu / %zu exact, %5zu close\n", field.name, exact, n, close);
        }
    }
    // The run must be the same run: the positions agree (bit for bit up to a rounding now and then).
    if (same[0] < compared * 9 / 10 || maxPositionError > 0.05)
        return fail("the simulated run drifts from the replay's samples: nothing written");

    // The dense samples: from the simulation up to the finish, from the original samples after it
    // (the game drives on without inputs; that stretch is interpolated). At the original samples'
    // times the original bytes, so the copy holds every one of them unchanged.
    const int dense = 10;
    const int step = period / dense;
    const size_t count = (parts.samples.size() - 1) * static_cast<size_t>(step) + 1;
    std::vector<Sample> samples(count);
    size_t fromSim = 0, interpolated = 0;
    for (size_t j = 0; j < count; j++) {
        const int ghostMs = static_cast<int>(j) * dense;
        if (j % static_cast<size_t>(step) == 0) {
            samples[j] = parts.samples[j / static_cast<size_t>(step)];
            continue;
        }
        const size_t k = j / static_cast<size_t>(step);
        const float f = static_cast<float>(j % static_cast<size_t>(step)) / static_cast<float>(step);
        Sample s = interpolate(parts.samples[k], parts.samples[std::min(k + 1, parts.samples.size() - 1)], f);
        const int t = stateTime(ghostMs);
        auto it = sim.states.find(t);
        if (t <= sim.finish && it != sim.states.end()) {
            encodeFromState(it->second, s);
            fillFromOriginal(parts.samples, period, ghostMs, s, !it->second.hasDamper);
            fromSim++;
        } else {
            interpolated++;
        }
        samples[j] = s;
    }
    say("copy: %zu samples every %d ms (%zu original, %zu simulated, %zu interpolated after the finish)\n", count, dense,
        parts.samples.size(), fromSim, interpolated);

    std::vector<uint8_t> copy;
    if (!writeCopy(parts, samples, dense, copy, error)) return fail(error);
    // Read back before writing.
    ReplayParts back;
    if (!parseReplay(copy, back, error)) return fail("the copy does not read back: " + error);
    if (back.samples.size() != count || back.head[3] != static_cast<uint32_t>(dense) || back.eventCount != 0 || back.raceTime != parts.raceTime)
        return fail("the copy reads back wrong");
    for (size_t j = 0; j < count; j++)
        if (memcmp(back.samples[j].b, samples[j].b, kSampleSize) != 0) return fail("the copy's samples read back wrong");

    if (opt.dryRun) {
        say("OK: dry run, %zu samples every %d ms (nothing written)\n", count, dense);
        return 0;
    }
    const std::wstring out = copyPath(opt.replay, opt.outDir);
    if (out.empty()) return fail("no free file name for the copy");
    if (!writeNew(out, copy, error)) return fail(error);
    say("wrote %s\n", narrow(out).c_str());
    const int checked = checkCopy(fv, packs, out, opt.replay);
    if (checked != 0) {
        DeleteFileW(out.c_str());
        return fail("the written copy failed its check and was removed");
    }
    const size_t slash = out.find_last_of(L"\\/");
    say("OK: %s\n", narrow(slash == std::wstring::npos ? out : out.substr(slash + 1)).c_str());
    return 0;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    Options opt;
    for (int i = 1; i < argc; i++) {
        const std::wstring a = argv[i];
        const auto next = [&](std::wstring& to) {
            if (i + 1 >= argc) return false;
            to = argv[++i];
            return true;
        };
        bool ok = true;
        if (a == L"--packs") ok = next(opt.packs);
        else if (a == L"--fv") ok = next(opt.fv);
        else if (a == L"--out-dir") ok = next(opt.outDir);
        else if (a == L"--check") ok = next(opt.check);
        else if (a == L"--original") ok = next(opt.original);
        else if (a == L"--report") opt.report = true;
        else if (a == L"--dry-run") opt.dryRun = true;
        else if (!a.empty() && a[0] != L'-' && opt.replay.empty()) opt.replay = a;
        else ok = false;
        if (!ok) return fail("unknown argument " + narrow(a), 2);
    }
    if (opt.replay.empty() && opt.check.empty())
        return fail("usage: tmvs_smoothreplay <replay> [--packs <folder>] [--fv <fv_shim.dll>] [--out-dir <folder>] [--report] [--dry-run]", 2);
    return run(opt);
}
