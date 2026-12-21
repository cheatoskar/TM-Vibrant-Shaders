// The menu's state without a host: presets, Intensity, presets per map type, Custom, share codes, map looks, saving.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>

#include "tmvs_model.h"

using namespace tmvs;

static int g_failed = 0;
#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c);            \
            g_failed++;                                                         \
        }                                                                       \
    } while (0)

struct MapStore : Store {
    std::map<std::string, std::string> values;
    std::string folder;
    bool get(const char* key, std::string& out) override {
        auto it = values.find(key);
        if (it == values.end()) return false;
        out = it->second;
        return true;
    }
    void set(const char* key, const std::string& value) override { values[key] = value; }
    std::string dataFolder() override { return folder; }
};

static bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

int main(int argc, char** argv) {
    const std::string folder = (argc > 1 ? std::string(argv[1]) : std::string("model_test_data"));
    std::error_code ec;
    std::filesystem::remove_all(folder, ec);
    MapStore store;
    store.folder = folder;

    // A new installation: Vibrant at Medium, presets per map type on.
    Config c;
    c.load(store);
    CHECK(c.preset == "Vibrant");
    CHECK(c.intensity == Intensity::Medium);
    CHECK(c.autoMood);
    CHECK(near(c.settings[F_Bloom], kPresetValues[0][1][F_Bloom][0]));

    // Presets per map type: Night on a night map, Golden Hour at dusk.
    c.onMapOpen("map-a");
    c.onMoodDetected(Mood::Night);
    CHECK(c.preset == "Night");
    CHECK(c.shownLookName() == "night");
    c.onMapOpen("map-b");
    c.onMoodDetected(Mood::Dusk);
    CHECK(c.preset == "Golden Hour");

    // A pick by hand holds for this map, the next map goes back to the map type's preset.
    CHECK(c.selectPreset("Neon"));
    CHECK(c.manualPick);
    c.onMoodDetected(Mood::Dusk);
    CHECK(c.preset == "Neon");
    c.onMapOpen("map-c");
    c.onMoodDetected(Mood::Dusk);
    CHECK(c.preset == "Golden Hour");

    // Intensity: built-in presets change with it.
    c.setIntensity(Intensity::Extreme);
    CHECK(near(c.settings[F_Bloom], kPresetValues[2][3][F_Bloom][0]));

    // Editing a setting makes it Custom; putting it back makes it the preset again.
    const float bloom = c.settings[F_Bloom];
    c.settings[F_Bloom] = bloom + 0.05f;
    c.lookEdited();
    CHECK(c.preset == kCustomPreset);
    CHECK(c.basePreset() == "Golden Hour");
    c.settings[F_Bloom] = bloom;
    c.lookEdited();
    CHECK(c.preset == "Golden Hour");

    // Custom survives a restart (save + load).
    c.settings[F_Saturation] = 1.37f;
    c.lookEdited();
    c.save(store);
    Config d;
    d.load(store);
    CHECK(d.preset == kCustomPreset);
    CHECK(d.basePreset() == "Golden Hour");
    CHECK(d.intensity == Intensity::Extreme);
    CHECK(near(d.settings[F_Saturation], 1.37f));
    CHECK(near(d.baseline()[F_Saturation], kPresetValues[2][3][F_Saturation][0]));

    // Reset: back to the base preset.
    CHECK(d.revertToBase());
    CHECK(d.preset == "Golden Hour");
    CHECK(near(d.settings[F_Saturation], kPresetValues[2][3][F_Saturation][0]));

    // An installation setting stays when the preset changes.
    d.settings[F_RoadSheenFix] = 0.0f;
    d.selectPreset("Vibrant");
    CHECK(d.settings[F_RoadSheenFix] == 0.0f);

    // Share codes: what goes out comes back.
    d.settings[F_Contrast] = 1.21f;
    d.lookEdited();
    const std::string code = d.shareCode();
    CHECK(code.rfind("TMVS1:", 0) == 0);
    Config e;
    e.load(store);
    std::string message;
    CHECK(e.applyShareCode("look at this " + code + " nice", message));
    CHECK(near(e.settings[F_Contrast], 1.21f));
    CHECK(e.preset == kCustomPreset);
    CHECK(e.basePreset() == "Vibrant");
    CHECK(!e.applyShareCode("hello", message));
    CHECK(message.find("TMVS1:") != std::string::npos);

    // Your own preset: saved as a look file the host can load, kept over a restart.
    CHECK(e.saveUserPreset("My Look", "Warm evening"));
    CHECK(e.preset == "My Look");
    CHECK(std::filesystem::exists(folder + "/looks/My Look.ini"));
    CHECK(e.presetDescription("My Look") == "Warm evening");
    CHECK(e.shownLookName() == "My Look");
    CHECK(!e.saveUserPreset("golden-hour")); // would hide the built-in look file
    CHECK(!e.saveUserPreset("Night"));
    e.save(store);
    Config f;
    f.load(store);
    CHECK(f.preset == "My Look");
    CHECK(near(f.settings[F_Contrast], 1.21f));
    f.deleteUserPreset("My Look");
    CHECK(!std::filesystem::exists(folder + "/looks/My Look.ini"));

    // Author's Shaders: a map's tag wins while it is open, your look comes back after it.
    Config g;
    g.load(store);
    g.selectPreset("Neon");
    Config tagged = g;
    tagged.selectPreset("Storm");
    tagged.settings[F_Bloom] = 0.2f;
    const std::string tag = tagged.mapTag();
    CHECK(tag.rfind("[TMVS:", 0) == 0);
    g.onMapComments("Fun map " + tag);
    CHECK(g.mapLookActive());
    CHECK(g.preset == kMapLookPreset);
    CHECK(std::fabs(g.settings[F_Bloom] - 0.2f) < 0.002f);
    CHECK(g.shownLookName() == "storm");
    g.onMapComments("no tag");
    CHECK(!g.mapLookActive());
    CHECK(g.preset == "Neon");
    CHECK(Config::withMapTag("Fun map [TMVS:AQ] end", "[TMVS:Ag]") == "Fun map  end [TMVS:Ag]");

    // The other pages' settings are saved under their key.
    g.setValue("Clips.Seconds", 20.0f);
    g.save(store);
    Config h;
    h.load(store);
    CHECK(near(h.value("Clips.Seconds", 30.0f), 20.0f));
    CHECK(near(h.value("Clips.Fps", 60.0f), 60.0f));

    // Saving waits 1.5 s after the first change.
    MapStore quiet;
    quiet.folder = folder;
    Config t;
    t.load(quiet);
    t.tick(quiet, 10.0);
    t.selectPreset("Dreamy");
    t.tick(quiet, 11.0);
    t.selectPreset("Neon");
    t.tick(quiet, 11.4);
    CHECK(quiet.values.empty());
    t.selectPreset("Dreamy");
    t.tick(quiet, 11.6);
    CHECK(quiet.values["General.Preset"] == "Dreamy");

    std::filesystem::remove_all(folder, ec);
    if (g_failed) {
        std::printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    std::printf("model_test: all checks passed\n");
    return 0;
}
