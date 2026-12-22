// Tests the presets per map type against the menu's ways of changing the look (src/config.cpp):
// Discard / Reset preset only undo your changes and leave the presets per map type on (until 2.2.0
// they counted as a hand pick that held on every map: no Night look on night maps afterwards), a
// hand pick holds on its map (also when it is loaded again) and ends on the next one, a pick made
// with no map open holds on the next map, a share code is a pick, "Remember preset picks" stores
// the pick as the map type's preset. Also your own presets (names, descriptions, deleting the one in use) and
// the author's text around a map's code. Exit code 0 = all passed.
#include "config.h"
#include "log.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>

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

size_t sizeOf(const Field& f) {
    switch (f.kind) {
    case Field::Bool: return sizeof(bool);
    case Field::Color: return sizeof(float) * 3;
    case Field::Int: return sizeof(int);
    default: return sizeof(float);
    }
}

// The settings of a built-in preset at the config's intensity, as the menu applies it.
Settings builtIn(const Config& config, Preset p) {
    Settings s = config.settings;
    applyPreset(s, p);
    applyIntensity(s, p, config.intensity);
    return s;
}

// How many settings differ (Enabled and the debug view are not the look's).
int diffs(const Settings& a, const Settings& b) {
    int n = 0;
    for (const Field& f : fields()) {
        if (!strcmp(f.key, "Enabled") || !strcmp(f.key, "DebugView")) continue;
        if (memcmp(reinterpret_cast<const char*>(&a) + f.offset, reinterpret_cast<const char*>(&b) + f.offset, sizeOf(f))) n++;
    }
    return n;
}

// A map loads: its UID first (the night-at-load decision), then its mood (the first gameplay frame).
void loadMap(Config& config, const char* uid, Mood mood) {
    config.onMapOpen(uid);
    config.onMoodDetected(mood);
}

// Your change to one setting (the menu's lookEdited).
void tweak(Config& config) {
    config.settings.bloom += 0.123f;
    config.preset = kCustomPreset;
}

} // namespace

int main() {
    Config& config = Config::get();
    const std::string vibrant = presetName(Preset::Vibrant), night = presetName(Preset::Night), neon = presetName(Preset::Neon),
                      golden = presetName(Preset::GoldenHour), horizon = presetName(Preset::Horizon);
    CHECK(config.autoMood && !config.manualPick && !config.rememberMoodPick);
    CHECK(config.moodPreset[static_cast<int>(Mood::Day)] == vibrant && config.moodPreset[static_cast<int>(Mood::Night)] == night);

    // The presets per map type work.
    loadMap(config, "MAP_NIGHT_A", Mood::Night);
    CHECK(config.preset == night);
    loadMap(config, "MAP_DAY_B", Mood::Day);
    CHECK(config.preset == vibrant);

    // My report of 2026-12-20: changes on the Shaders page, Discard: the next night map had no Night look.
    tweak(config);
    CHECK(config.preset == kCustomPreset && config.basePreset() == vibrant);
    CHECK(config.revertToBase());
    CHECK(config.preset == vibrant);
    CHECK(diffs(config.settings, builtIn(config, Preset::Vibrant)) == 0);
    CHECK(!config.manualPick);
    CHECK(config.autoMood);
    CHECK(config.moodPreset[static_cast<int>(Mood::Night)] == night && config.moodPreset[static_cast<int>(Mood::Day)] == vibrant &&
          config.moodPreset[static_cast<int>(Mood::Dusk)] == golden);
    CHECK(diffs(config.lookForMood(Mood::Night), builtIn(config, Preset::Night)) == 0); // what real night at load decides with
    loadMap(config, "MAP_NIGHT_C", Mood::Night);
    CHECK(config.preset == night);

    // Discard on a night map: the Night preset again, and the next day map gets its preset.
    tweak(config);
    CHECK(config.revertToBase() && config.preset == night && !config.manualPick);
    loadMap(config, "MAP_DAY_D", Mood::Day);
    CHECK(config.preset == vibrant);

    // Your unsaved changes still hold over a map change (a map change must not throw them away);
    // Discard afterwards goes back to their preset and the map type presets stay on.
    tweak(config);
    loadMap(config, "MAP_NIGHT_E", Mood::Night);
    CHECK(config.preset == kCustomPreset);
    CHECK(config.revertToBase() && config.preset == vibrant && !config.manualPick);
    loadMap(config, "MAP_DAY_F", Mood::Day);
    loadMap(config, "MAP_NIGHT_G", Mood::Night);
    CHECK(config.preset == night);

    // A hand pick holds on its map, also when the same map is loaded again (restart, replay, export).
    CHECK(config.selectPreset(horizon));
    CHECK(config.manualPick && config.preset == horizon);
    CHECK(diffs(config.lookForMood(Mood::Night), builtIn(config, Preset::Horizon)) == 0);
    config.onMoodDetected(Mood::Night);
    CHECK(config.preset == horizon);
    config.onMapOpen(""); // back to the menu
    CHECK(config.manualPick);
    loadMap(config, "MAP_NIGHT_G", Mood::Night); // its replay
    CHECK(config.manualPick && config.preset == horizon);
    // ... and a tweak plus Discard on it keeps the pick for this map.
    tweak(config);
    CHECK(config.revertToBase() && config.preset == horizon && config.manualPick);
    // The next map ends it: its own preset, also when its type is the same as the last map's.
    config.onMapOpen("MAP_NIGHT_H");
    CHECK(!config.manualPick);
    CHECK(diffs(config.lookForMood(Mood::Night), builtIn(config, Preset::Night)) == 0);
    config.onMoodDetected(Mood::Night);
    CHECK(config.preset == night);

    // A pick on a night map, then a day map: the day preset.
    CHECK(config.selectPreset(neon));
    loadMap(config, "MAP_DAY_I", Mood::Day);
    CHECK(!config.manualPick && config.preset == vibrant);

    // A pick with no map open (the menu) holds on the next map, and ends on the one after it.
    config.onMapOpen("");
    CHECK(config.selectPreset(horizon));
    loadMap(config, "MAP_NIGHT_J", Mood::Night);
    CHECK(config.manualPick && config.preset == horizon);
    loadMap(config, "MAP_DAY_K", Mood::Day);
    CHECK(!config.manualPick && config.preset == vibrant);

    // The Maps page's button and choosing a map type's preset still end a pick at once.
    CHECK(config.selectPreset(neon));
    config.resumeMoodPresets();
    CHECK(!config.manualPick && config.preset == vibrant);

    // A share code that is exactly a built-in preset is a pick (on this map); an edited one is your
    // unsaved look, and Discard of it is not a pick.
    std::string message;
    CHECK(config.applyShareCode(shareCodeFor(builtIn(config, Preset::Neon)), message));
    CHECK(config.preset == neon && config.manualPick);
    loadMap(config, "MAP_NIGHT_L", Mood::Night);
    CHECK(!config.manualPick && config.preset == night);
    Settings edited = builtIn(config, Preset::Neon);
    edited.bloom += 0.2f;
    CHECK(config.applyShareCode(shareCodeFor(edited), message));
    CHECK(config.preset == kCustomPreset && config.basePreset() == neon && !config.manualPick);
    CHECK(config.revertToBase() && config.preset == neon && !config.manualPick);
    loadMap(config, "MAP_DAY_M", Mood::Day);
    CHECK(config.preset == vibrant);

    // "Remember preset picks": a pick becomes the map type's preset, no pick that ends.
    config.rememberMoodPick = true;
    CHECK(config.selectPreset(golden));
    CHECK(!config.manualPick && config.moodPreset[static_cast<int>(Mood::Day)] == golden);
    tweak(config);
    CHECK(config.revertToBase() && config.preset == golden && config.moodPreset[static_cast<int>(Mood::Day)] == golden);
    config.rememberMoodPick = false;
    config.moodPreset[static_cast<int>(Mood::Day)] = vibrant;

    // Presets per map type off: Discard keeps them off, a pick is no pick.
    config.autoMood = false;
    tweak(config);
    CHECK(config.revertToBase() && !config.autoMood && !config.manualPick);
    CHECK(config.selectPreset(neon) && !config.manualPick);
    config.autoMood = true;

    // Your own presets, in testdata\\presets (tools/testenv.cpp). A name is cut between two characters.
    config.load();
    config.autoMood = false;
    const std::string cjk = "\xE7\xAB\x8B";
    std::string longName;
    for (int i = 0; i < 14; i++) longName += cjk; // 42 bytes: 40 would cut the last character
    CHECK(config.saveUserPreset(longName, "My line"));
    CHECK(config.preset == longName.substr(0, 39) && config.isUserPreset(config.preset));
    CHECK(config.presetDescription(config.preset) == "My line");
    config.setPresetDescription(config.preset, std::string(139, 'c') + "\xC3\xBC");
    CHECK(config.presetDescription(config.preset) == std::string(139, 'c'));
    config.setPresetDescription(config.preset, std::string(138, 'c') + "\xC3\xBC");
    CHECK(config.presetDescription(config.preset) == std::string(138, 'c') + "\xC3\xBC"); // 140 bytes fit
    config.deleteUserPreset(config.preset);

    // The preset in use deleted: its look stays as Custom, Discard and Reset preset go back to Vibrant.
    CHECK(config.selectPreset(neon));
    CHECK(config.saveUserPreset("Test evening"));
    const Settings evening = config.settings;
    config.deleteUserPreset("Test evening");
    CHECK(config.preset == kCustomPreset && diffs(config.settings, evening) == 0);
    CHECK(config.basePreset() == vibrant);
    CHECK(diffs(config.baseline(), builtIn(config, Preset::Vibrant)) == 0);
    CHECK(config.revertToBase() && config.preset == vibrant);
    CHECK(diffs(config.settings, builtIn(config, Preset::Vibrant)) == 0);
    // Deleted while a map shows its Author's Shader: your look comes back the same way.
    CHECK(config.selectPreset(neon) && config.saveUserPreset("Test evening"));
    config.useMapLooks = true;
    config.onMapComments("[TMVS] Preset=Storm");
    CHECK(config.preset != "Test evening");
    config.deleteUserPreset("Test evening");
    config.onMapComments("");
    CHECK(config.preset == kCustomPreset && diffs(config.settings, evening) == 0);
    CHECK(config.revertToBase() && config.preset == vibrant);
    // Another preset deleted: the one in use keeps its base.
    CHECK(config.saveUserPreset("Test other") && config.selectPreset(neon));
    config.deleteUserPreset("Test other");
    CHECK(config.preset == neon && config.basePreset() == neon);
    config.autoMood = true;

    // The map's code: the author's own text stays, also behind a code without its ] (cut off).
    CHECK(Config::withMapTag("Fun map [TMVS:AQ] end", "[TMVS:Ag]") == "Fun map  end [TMVS:Ag]");
    CHECK(Config::withMapTag("Fun [TMVS:AQ\r\nID] end", "[TMVS:Ag]") == "Fun  end [TMVS:Ag]");
    CHECK(Config::withMapTag("Fun map [TMVS] Preset=Neon\r\nend", "[TMVS:Ag]") == "Fun map \r\nend [TMVS:Ag]");
    CHECK(Config::withMapTag("Fun map [TMVS:AQID by me, thanks!", "[TMVS:Ag]") == "Fun map  by me, thanks! [TMVS:Ag]");
    CHECK(Config::withMapTag("[TMVS:AQID\nBy me [v2], thanks", "[TMVS:Ag]") == "\nBy me [v2], thanks [TMVS:Ag]");
    CHECK(Config::withMapTag("[TMVS:", "[TMVS:Ag]") == "[TMVS:Ag]");

    printf("%s (%d failed)\n", g_failed ? "FAILED" : "all passed", g_failed);
    return g_failed ? 1 : 0;
}
