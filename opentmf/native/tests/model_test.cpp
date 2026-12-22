// The menu's state without a host: presets, Intensity, presets per map type, Custom, share codes, map looks, saving.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#if !defined(_WIN32)
#include <unistd.h>
#endif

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

// tmvs_codes.txt: what the mod itself writes (tools/presetdump.cpp --codes, from src/config.cpp). The menu has to write
// the same share codes, map codes and preset files, and read the mod's.
struct ModCase {
    std::string name, code, tag, again, message, ini;
    std::vector<std::pair<std::string, std::string>> set;
};

static std::vector<ModCase> readCases(const char* path) {
    std::vector<ModCase> cases;
    std::ifstream file(path, std::ios::binary);
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t bar = line.find('|');
        if (bar == std::string::npos) continue;
        const std::string kind = line.substr(0, bar), rest = line.substr(bar + 1);
        if (kind == "case") {
            cases.push_back({});
            cases.back().name = rest;
        }
        if (cases.empty()) continue;
        ModCase& c = cases.back();
        if (kind == "code") c.code = rest;
        if (kind == "tag") c.tag = rest;
        if (kind == "again") c.again = rest;
        if (kind == "message") c.message = rest;
        if (kind == "ini") c.ini += rest + "\n";
        if (kind == "set") c.set.emplace_back(rest.substr(0, rest.find('|')), rest.substr(rest.find('|') + 1));
    }
    return cases;
}

static std::string readText(const std::string& path) {
    std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
    std::string all((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    std::string out;
    for (char ch : all) {
        if (ch != '\r') out += ch;
    }
    return out;
}

static void expectSame(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    size_t at = 0;
    while (at < got.size() && at < want.size() && got[at] == want[at]) at++;
    const size_t from = at > 40 ? at - 40 : 0;
    std::printf("FAIL %s differs at %zu:\n  menu %s\n  mod  %s\n", what.c_str(), at, got.substr(from, 100).c_str(), want.substr(from, 100).c_str());
    g_failed++;
}

static void checkAgainstTheMod(const std::string& folder) {
    const std::vector<ModCase> cases = readCases(TMVS_CODES);
    CHECK(cases.size() == static_cast<size_t>(kPresetCount) * 4 + 12);
    int number = 0;
    for (const ModCase& mod : cases) {
        MapStore store;
        store.folder = folder;
        Config c;
        c.load(store);
        const std::string preset = mod.name.substr(0, mod.name.find('|')), level = mod.name.substr(mod.name.find('|') + 1);
        const int b = builtInIndex(preset);
        CHECK(b >= 0);
        if (b < 0) continue;
        if (level != "edited") {
            c.setIntensity(static_cast<Intensity>(std::atoi(level.c_str())));
            c.selectPreset(preset);
            expectSame(mod.name + ": share code", c.shareCode(), mod.code);
            expectSame(mod.name + ": map code", c.mapTag(), mod.tag);
            continue;
        }
        c.settings = defaultLook();
        for (int i = 0; i < kFieldCount; i++) { // applyPreset, no Intensity
            for (int k = 0; k < 3 && !kFields[i].kept; k++) c.settings.v[i][k] = kPresetRaw[b][i][k];
        }
        for (const auto& s : mod.set) {
            const int i = fieldIndex(s.first.c_str());
            if (i < 0) continue; // a setting of TrackMania 2 or VR only
            float* v = c.settings.v[i];
            if (std::sscanf(s.second.c_str(), "%f;%f;%f", &v[0], &v[1], &v[2]) < 1) CHECK(false);
        }
        const Look look = c.settings;
        c.lookEdited();
        expectSame(mod.name + ": share code", c.shareCode(), mod.code);
        expectSame(mod.name + ": map code", c.mapTag(), mod.tag);
        // the mod's code read here and written again, as the mod does
        Config other;
        other.load(store);
        std::string message;
        CHECK(other.applyShareCode(mod.code, message));
        expectSame(mod.name + ": code read and written again", other.shareCode(), mod.again);
        expectSame(mod.name + ": message", message, mod.message);
        // the preset file: written the same, and the mod's read back to the same look
        const std::string name = "Case " + std::to_string(number);
        c.settings = look;
        CHECK(c.saveUserPreset(name, "Line " + std::to_string(number)));
        expectSame(mod.name + ": preset file", readText(folder + "/looks/" + name + ".ini"), mod.ini);
        {
            std::ofstream file(std::filesystem::u8path(folder + "/looks/From the mod.ini"), std::ios::binary);
            file << mod.ini;
        }
        c.rescanUserPresets();
        CHECK(c.selectPreset("From the mod"));
        CHECK(c.saveUserPreset("Again", "Line " + std::to_string(number)));
        expectSame(mod.name + ": the mod's preset file read and written again", readText(folder + "/looks/Again.ini"), mod.ini);
        number++;
    }
}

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
    // A code without its ] (cut off): the author's text behind it stays, also up to a ] of its own.
    CHECK(Config::withMapTag("Fun map [TMVS:AQID by me, thanks!", "[TMVS:Ag]") == "Fun map  by me, thanks! [TMVS:Ag]");
    CHECK(Config::withMapTag("[TMVS:AQID\nBy me [v2], thanks", "[TMVS:Ag]") == "\nBy me [v2], thanks [TMVS:Ag]");
    CHECK(Config::withMapTag("Fun [TMVS:AQ\r\nID] end", "[TMVS:Ag]") == "Fun  end [TMVS:Ag]");

    // The other pages' settings are saved under their key.
    g.setValue("Clips.Seconds", 20.0f);
    g.save(store);
    Config h;
    h.load(store);
    CHECK(near(h.value("Clips.Seconds", 30.0f), 20.0f));
    CHECK(near(h.value("Clips.Fps", 60.0f), 60.0f));

    // Texts of the menu (a page's own window) are kept too.
    g.setText("Windows.studio", "1,0,1,10,20,300,400,80");
    g.save(store);
    Config w;
    w.load(store);
    CHECK(w.text("Windows.studio") == "1,0,1,10,20,300,400,80");
    CHECK(w.text("Windows.maps").empty());
    CHECK(!w.dirty());

    // The installation's settings are held to their range, as config.cpp does.
    {
        MapStore wild;
        wild.folder = folder;
        wild.values = {{"Settings.VideoCodec", "9"}, {"Settings.AntiAliasing", "2"}, {"Settings.MSAASamples", "64"}, {"Settings.TextureFiltering", "-3"},
                       {"Settings.VideoShutter", "10"}, {"Settings.RenderScale", "0.1"}, {"Settings.EngineMoon", "7"}};
        Config held;
        held.load(wild);
        CHECK(held.settings.i(F_VideoCodec) == 1);
        CHECK(held.settings.i(F_AntiAliasing) == 1);
        CHECK(held.settings.i(F_MSAASamples) == 8);
        CHECK(held.settings.i(F_TextureFiltering) == 0);
        CHECK(near(held.settings[F_VideoShutter], 45.0f));
        CHECK(near(held.settings[F_RenderScale], 0.5f));
        CHECK(held.settings.i(F_EngineMoon) == 1);
        // from before the one anti-aliasing choice, and the ghost's colour from before its switch
        wild.values = {{"Settings.TAA", "0"}, {"Settings.FXAA", "0"}, {"Settings.GhostColor", "1,0.2,0.2"}, {"Settings.GhostVisibility", "0.5"}};
        Config old;
        old.load(wild);
        CHECK(old.settings.i(F_AntiAliasing) == 0);
        CHECK(old.settings.on(F_GhostTint));
        wild.values = {{"Settings.TAA", "1"}, {"Settings.GhostColor", "1,1,1"}, {"Settings.GhostVisibility", "0.5"}};
        Config white;
        white.load(wild);
        CHECK(white.settings.i(F_AntiAliasing) == 1);
        CHECK(!white.settings.on(F_GhostTint));
        // a Custom look from before SMAA keeps its FXAA
        wild.values = {{"General.Preset", kCustomPreset}, {"Settings.FXAA", "1"}};
        Config fxaa;
        fxaa.load(wild);
        CHECK(!fxaa.settings.on(F_SMAA));
    }

    checkAgainstTheMod(folder);

    // Preset files as the mod writes them: Windows' code page, or UTF-16. OpenTMF needs UTF-8.
    {
        const std::string ini = "[Preset]\r\nBloom=0.31\r\n[Info]\r\nDescription=Gr\xFC\xDF" "e \x80\r\n";
        std::ofstream(std::filesystem::u8path(folder + "/looks/Ansi.ini"), std::ios::binary) << ini;
        std::string wide = "\xFF\xFE";
        for (char ch : ini) {
            wide += ch == '\x80' ? '\xAC' : ch;
            wide += ch == '\x80' ? '\x20' : '\0';
        }
        std::ofstream(std::filesystem::u8path(folder + "/looks/Wide.ini"), std::ios::binary) << wide;
        MapStore other;
        other.folder = folder;
        Config u;
        u.load(other);
        for (const char* name : {"Ansi", "Wide"}) {
            CHECK(u.presetDescription(name) == "Gr\xC3\xBC\xC3\x9F" "e \xE2\x82\xAC");
            CHECK(u.selectPreset(name));
            CHECK(near(u.settings[F_Bloom], 0.31f));
            expectSame(std::string(name) + ".ini is UTF-8 now", readText(folder + "/looks/" + name + ".ini"),
                       "[Preset]\nBloom=0.31\n[Info]\nDescription=Gr\xC3\xBC\xC3\x9F" "e \xE2\x82\xAC\n");
        }
    }

    // Found reading the code on 2026-12-22; each of these failed before its fix.
    {
        namespace fs = std::filesystem;
        MapStore mine;
        mine.folder = folder;
        Config p;
        p.load(mine);
        // A name is cut between two characters: half of one is no file name on Windows and no setting for the host.
        CHECK(sanitizeName(std::string(39, 'a') + "\xC3\xBC") == std::string(39, 'a'));
        CHECK(sanitizeName(std::string(38, 'a') + "\xC3\xBC" "b") == std::string(38, 'a') + "\xC3\xBC");
        std::string cjk;
        for (int i = 0; i < 14; i++) cjk += "\xE7\xAB\x8B";
        CHECK(p.saveUserPreset(cjk));
        CHECK(p.preset == cjk.substr(0, 39));
        CHECK(p.isUserPreset(p.preset));
        p.deleteUserPreset(p.preset);

        // Saved over: the file is replaced as a whole, so its other name still has the old one.
        CHECK(p.selectPreset("Vibrant"));
        p.settings[F_Contrast] = 1.11f;
        CHECK(p.saveUserPreset("Sunny", "My evening"));
        const std::string file = folder + "/looks/Sunny.ini", link = folder + "/Sunny-link.ini";
        std::error_code le;
        fs::create_hard_link(file, link, le);
        CHECK(!le);
        const std::string old = readText(link);
        p.settings[F_Contrast] = 1.22f;
        CHECK(p.saveUserPreset("Sunny"));
        CHECK(readText(link) == old && readText(file) != old);
        CHECK(p.presetDescription("Sunny") == "My evening");
        CHECK(!fs::exists(file + ".tmp"));

        // Another spelling. The same file (Windows, Android): it goes on under its name, with its line. Else a second one.
        const bool sameFile = fs::exists(folder + "/looks/SUNNY.ini");
        p.settings[F_Contrast] = 1.33f;
        CHECK(p.saveUserPreset("sunny"));
        CHECK(p.preset == (sameFile ? "Sunny" : "sunny"));
        CHECK(p.isUserPreset(p.preset));
        CHECK(p.presetDescription("Sunny") == "My evening");
        p.save(mine);
        Config q;
        q.load(mine);
        CHECK(q.preset == p.preset && near(q.settings[F_Contrast], 1.33f));

        // The preview reads its file once, not every frame, and anew the next time.
        std::ofstream(folder + "/looks/Seen.ini", std::ios::binary) << "[Preset]\r\nBloom=0.25\r\n";
        q.rescanUserPresets();
        q.previewPreset = "Seen";
        CHECK(near(q.shownLook()[F_Bloom], 0.25f));
        std::ofstream(folder + "/looks/Seen.ini", std::ios::binary) << "[Preset]\r\nBloom=0.75\r\n";
        CHECK(near(q.shownLook()[F_Bloom], 0.25f));
        q.previewPreset.clear();
        q.shownLook();
        q.previewPreset = "Seen";
        CHECK(near(q.shownLook()[F_Bloom], 0.75f));
        q.previewPreset.clear();

        // A line for a preset whose file cannot be read: no file without settings in its place.
        fs::remove(folder + "/looks/Seen.ini");
        q.setPresetDescription("Seen", "gone");
        CHECK(!fs::exists(folder + "/looks/Seen.ini"));

        // A description is cut between two characters too, typed or read from a file.
        std::ofstream(folder + "/looks/Seen.ini", std::ios::binary)
            << "[Info]\r\nDescription=" << std::string(254, 'b') << "\xC3\xBC\r\n[Preset]\r\nBloom=0.5\r\n";
        q.rescanUserPresets();
        CHECK(q.presetDescription("Seen") == std::string(254, 'b'));
        q.setPresetDescription("Seen", std::string(139, 'c') + "\xC3\xBC");
        CHECK(q.presetDescription("Seen") == std::string(139, 'c'));

#if !defined(_WIN32)
        // Saved over a file I may not read: refused, its description would be lost. (root reads everything; Windows
        // refuses the replacement by itself while another program holds the file.)
        if (geteuid() != 0) {
            const std::string locked = readText(folder + "/looks/Seen.ini");
            fs::permissions(folder + "/looks/Seen.ini", fs::perms::none);
            CHECK(!q.saveUserPreset("Seen"));
            fs::permissions(folder + "/looks/Seen.ini", fs::perms::owner_read | fs::perms::owner_write);
            CHECK(readText(folder + "/looks/Seen.ini") == locked);
        }
#endif
        fs::remove(folder + "/looks/Seen.ini");
        q.rescanUserPresets();

        // The preset in use deleted: its look stays as Custom, and Discard has something to go back to.
        const std::string gone = q.preset;
        q.deleteUserPreset(gone);
        CHECK(q.preset == kCustomPreset && near(q.settings[F_Contrast], 1.33f));
        CHECK(q.basePreset() == "Vibrant");
        CHECK(q.revertToBase());
        CHECK(q.preset == "Vibrant");
    }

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
