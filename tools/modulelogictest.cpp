// TMVS 2.0 logic test (development tool), no device: the module states (src/modules/modules.h), the
// settings shared by the standalone and the Horizon modules (a 1.5 settings.ini taken over, the TMVS
// module's block that never writes Enabled=0, SettingsVersion), and the checkpoint clips' sectors
// (clips::CheckpointTracker). Its files go to <exe folder>\testdata (tools/testenv.cpp).
#include "callerscan.h"
#include "clips/clips.h"
#include "config.h"
#include "keys.h"
#include "log.h"
#include "modules/modules.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

using namespace tmshaders;

namespace {

int g_failures = 0, g_checks = 0;

void check(bool ok, const char* what) {
    g_checks++;
    if (!ok) g_failures++;
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
}

std::string readText(const std::wstring& path) {
    std::ifstream f(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

void writeText(const std::wstring& path, const std::string& text) {
    std::ofstream f(path, std::ios::binary);
    f << text;
}

void testModules() {
    printf("module states\n");
    check(!modules::hosted(), "not hosted until tmvs-core.dll says so");
    for (int i = 0; i < modules::kCount; i++) check(modules::on(static_cast<modules::Id>(i)), "standalone: every module counts as on");
    check(!modules::upscaleOnly(0.5f), "standalone: never upscale-only (the standalone's FSR runs with the shaders, as in 1.5)");
    modules::setHosted();
    check(!modules::on(modules::kShaders) && !modules::on(modules::kCapture), "hosted: nothing on before the plugins attach");
    modules::setAttached(modules::kUpscaling, true);
    modules::setEnabled(modules::kUpscaling, true);
    check(modules::on(modules::kUpscaling), "hosted: attached and enabled is on");
    check(modules::upscaleOnly(0.67f) && !modules::upscaleOnly(1.0f), "Upscaling without Shaders: upscale-only below scale 1");
    modules::setAttached(modules::kShaders, true);
    modules::setEnabled(modules::kShaders, true);
    check(!modules::upscaleOnly(0.67f), "with Shaders the pipeline scales as before");
    check(modules::upscaleOnly(0.67f, false), "with Shaders but the effects off (effects key): upscale-only");
    modules::setEnabled(modules::kShaders, false);
    check(!modules::on(modules::kShaders) && modules::attached(modules::kShaders), "switched off: attached, not on");
    const uint32_t changes = modules::takeChanges();
    check((changes & (1u << modules::kShaders)) && (changes & (1u << modules::kUpscaling)) && modules::takeChanges() == 0,
          "changes are reported once");
}

void testSettings() {
    printf("settings shared with the standalone (settings.ini)\n");
    const std::wstring ini = log::dataDir() + L"\\settings.ini";
    // A 1.5 file: no SettingsVersion, the effects on, a preset and a key of its own, a section of someone else's.
    writeText(ini, "[General]\r\nPreset=Golden Hour\r\nEnabled=1\r\nCheckForUpdates=0\r\n[Keys]\r\nEffects=F5\r\n[Mine]\r\nkeep=yes\r\n");
    Config& config = Config::get();
    config.load();
    check(config.settingsVersionRead() == 1, "a 1.5 file reads as version 1");
    check(config.preset == "Golden Hour" && config.settings.enabled, "its preset and Enabled are taken over");
    config.setShadersBlocked(true);
    check(!config.settings.enabled && config.shadersBlocked(), "TMVS module off: the effects are off");
    config.save();
    std::string text = readText(ini);
    check(text.find("Enabled=1") != std::string::npos && text.find("Enabled=0") == std::string::npos,
          "saved while blocked: settings.ini keeps Enabled=1 (the standalone finds the effects on)");
    check(text.find("SettingsVersion=2") != std::string::npos, "SettingsVersion=2 written");
    check(text.find("[Mine]") != std::string::npos && text.find("keep=yes") != std::string::npos, "a section it doesn't know is kept");
    config.load();
    check(!config.settings.enabled && config.settingsVersionRead() == 2, "loaded again while blocked: still off, version 2");
    config.setShadersBlocked(false);
    check(config.settings.enabled, "the block ends: the effects are back as they were");
    // F7 off in the standalone, then the modules: off stays off after the block too.
    config.settings.enabled = false;
    config.save();
    config.setShadersBlocked(true);
    config.setShadersBlocked(false);
    check(!config.settings.enabled, "effects switched off by you stay off after a block");
    config.settings.enabled = true;
    config.save();
}

// [General] and [Settings] of an ini as key -> value (as written).
std::map<std::string, std::string> iniValues(const std::string& text) {
    std::map<std::string, std::string> out;
    std::istringstream in(text);
    std::string line, section;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == ';') continue;
        if (line[0] == '[') {
            section = line;
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos || (section != "[General]" && section != "[Settings]")) continue;
        out[section + line.substr(0, eq)] = line.substr(eq + 1);
    }
    return out;
}

// A real settings.ini (TMVS_TEST_INI=<path>, copied, never written) kept over a restart: loaded, saved,
// loaded again (the next start), then a map of each mood: every [General]/[Settings] value as it was.
void testRestart() {
    wchar_t source[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"TMVS_TEST_INI", source, MAX_PATH)) {
        printf("settings over a restart: skipped (TMVS_TEST_INI not set)\n");
        return;
    }
    printf("settings over a restart (%ls)\n", source);
    const std::wstring ini = log::dataDir() + L"\\settings.ini";
    const std::string original = readText(source);
    writeText(ini, original);
    const auto before = iniValues(original);
    Config& config = Config::get();
    config.load();
    config.save();
    config.load(); // the next start
    const char* moods[] = {"day", "dusk", "night"};
    for (int m = 0; m < 3; m++) config.onMoodDetected(static_cast<Mood>(m));
    config.save();
    const auto after = iniValues(readText(ini));
    int changed = 0;
    for (const auto& kv : before) {
        auto it = after.find(kv.first);
        const std::string now = it == after.end() ? "(gone)" : it->second;
        // Numbers as numbers: 0.8 and 0.8000 are the same value.
        bool same = now == kv.second;
        if (!same && it != after.end()) {
            char* e1 = nullptr;
            char* e2 = nullptr;
            const double a = strtod(kv.second.c_str(), &e1), b = strtod(now.c_str(), &e2);
            same = e1 && !*e1 && e2 && !*e2 && fabs(a - b) < 1e-4;
        }
        if (same || kv.first == "[General]LastMood" || kv.first == "[General]SettingsVersion") continue;
        if (changed++ < 30) printf("  changed: %s  %s -> %s\n", kv.first.c_str(), kv.second.c_str(), now.c_str());
    }
    (void)moods;
    check(changed == 0, "every value of the file kept over a restart and a map of each mood");
}

void testCheckpoints() {
    printf("checkpoint clips: the sectors\n");
    clips::CheckpointTracker t;
    clips::SectorClip s;
    const int race = 1;
    check(!t.update(&race, 0, false, -1, s), "the start: nothing");
    check(t.update(&race, 1, false, 12340, s) && s.index == 1 && s.fromMs == -1 && s.toMs == 12340, "CP 1: from the start to 12.34 s");
    check(!t.update(&race, 1, false, 12340, s), "the same frame again: nothing");
    check(t.update(&race, 2, false, 25010, s) && s.index == 2 && s.fromMs == 12340 && s.toMs == 25010, "CP 2: from CP 1 to CP 2");
    check(!t.update(&race, 3, true, 40000, s), "the finish: no sector clip (the run's clip has it)");
    check(!t.update(&race, 0, false, -1, s), "a restart: nothing");
    check(t.update(&race, 1, false, 11000, s) && s.fromMs == -1 && s.toMs == 11000, "after the restart CP 1 counts from the start again");
    const int other = 2;
    check(!t.update(&other, 2, false, 30000, s), "another race (a new map) starts over without a clip");
    check(t.update(&other, 4, false, 50000, s) && s.index == 4 && s.fromMs == 30000, "two checkpoints in one read: the last one's sector");
}

// Menu text fields: the keyboard's buffered key events (DirectInput GetDeviceData, what the game makes its
// respawn / give-up / enter events of) lose their key-down entries, the key-up ones stay in order.
void testKeyEvents() {
    struct Data {
        DWORD ofs, value, time, sequence, app;
    };
    Data d[5] = {{0x0e, 0x80, 1, 1, 0},  // Backspace down
                 {0x1c, 0x00, 2, 2, 0},  // Enter up (held before the field took the keys)
                 {0xd3, 0x80, 3, 3, 0},  // Delete down
                 {0x1c, 0x80, 4, 4, 0},  // Enter down
                 {0x0e, 0x00, 5, 5, 0}}; // Backspace up
    const DWORD left = keys::keyEventsFilter(d, sizeof(Data), 5);
    check(left == 2 && d[0].ofs == 0x1c && d[0].value == 0 && d[1].ofs == 0x0e && d[1].value == 0 && d[1].time == 5,
          "key events: Backspace, Delete and Enter presses dropped, the two releases kept in order");
    check(keys::keyEventsFilter(nullptr, sizeof(Data), 3) == 3 && keys::keyEventsFilter(d, 8, 2) == 2,
          "key events: no data or an unknown element size left alone");
}

void testCallerScan() {
    // A fake game code section with a call (E8 rel32) before 0x40 and plain bytes elsewhere.
    static unsigned char code[0x100] = {};
    code[0x40 - 5] = 0xE8;
    code[0x80 - 2] = 0xFF;
    code[0x80 - 1] = 0xD0; // call eax
    const uintptr_t begin = reinterpret_cast<uintptr_t>(code), end = begin + sizeof(code);
    auto isReturn = [](uintptr_t v) { return callerscan::callBefore(reinterpret_cast<const unsigned char*>(v)); };
    // A pass-through hook: some locals, then the game's return address.
    uintptr_t passThrough[6] = {0x1234, 0, begin + 0x20 /* data in the code, no call before it */, 0x7fff0000, begin + 0x40, 0};
    check(callerscan::firstReturnInto(passThrough, 6, begin, end, isReturn) == 4, "caller scan: the game's return address found past locals and data");
    // A mod's own draw: no return address into the game within the words scanned.
    uintptr_t own[4] = {0x1234, begin + 0x20, 0x7fff0000, 0};
    check(callerscan::firstReturnInto(own, 4, begin, end, isReturn) == -1, "caller scan: a mod's own draw has no game return address");
    uintptr_t indirect[2] = {0, begin + 0x80};
    check(callerscan::firstReturnInto(indirect, 2, begin, end, isReturn) == 1, "caller scan: an indirect call (call eax) counts");
}

} // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    testModules();
    testSettings();
    testCheckpoints();
    testKeyEvents();
    testCallerScan();
    testRestart();
    printf("modulelogictest: %d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
