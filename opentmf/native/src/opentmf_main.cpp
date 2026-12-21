// The native part of the tmvs-look package on OpenTMF: the TMVS menu as menu pages (horizon_on_opentmf.h), its state
// saved in the plugin's settings, and every frame the look on the host: the look file and level (shader_set_look, ABI
// 1.1; shader_load_look before), then each param of the pack (shader_set_*), the LUT and the passes for Effects on/off.
#include "imgui.h"
#define HZOT_DRAW_OVERLAY
#define HZOT_ON_EVENT
#define HZOT_SET_ENABLED
#define HZOT_ON_FRAME
// shader: the pack's params; game events: the map's mood, uid and comments, the race's times; frame: auto quality (both
// read-game).
#define HZOT_EXTRA_CAPS (OTMF_CAP_SHADER | OTMF_CAP_GAME_EVENTS | OTMF_CAP_FRAME)
#define HORIZON_ON_OPENTMF_IMPLEMENTATION
#include "horizon_on_opentmf.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "autoquality.h"
#include "horizon_imgui.h"
#include "horizon_ui/ckui.h"
#include "menu_pages.h"
#include "misc.h"
#include "plugin_log.h"
#include "race.h"
#include "thumbs.h"
#include "tmvs_model.h"

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#ifndef TMVS_VERSION
#define TMVS_VERSION "2.3.0"
#endif

namespace fs = std::filesystem;
using namespace tmvs;

namespace {

const OtmfHostApi* g_o = nullptr;
OtmfPluginHandle g_p = nullptr;
bool g_ui = false;
bool g_running = false;

std::string folderNoSlash(std::string s) {
    while (!s.empty() && (s.back() == '/' || s.back() == '\\')) s.pop_back();
    return s;
}

// The plugin's settings (<data>/plugins/settings/tmvs-look.json) and data folder.
struct HostStore : Store {
    bool get(const char* key, std::string& out) override {
        if (!g_o || !g_o->get_string) return false;
        static const char kMissing[] = "\x01missing";
        std::vector<char> buf(256);
        for (;;) {
            const int32_t n = g_o->get_string(g_p, key, kMissing, buf.data(), static_cast<uint32_t>(buf.size()));
            if (n < 0) return false;
            if (static_cast<size_t>(n) < buf.size()) break;
            buf.resize(static_cast<size_t>(n) + 1);
        }
        out = buf.data();
        return out != kMissing;
    }
    void set(const char* key, const std::string& value) override {
        if (g_o && g_o->set_string) g_o->set_string(g_p, key, value.c_str());
    }
    std::string dataFolder() override {
        const char* d = g_o && g_o->data_folder ? g_o->data_folder(g_p) : nullptr;
        return folderNoSlash(d ? d : ".");
    }
};

HostStore g_store;
Config g_config;
MenuContext g_menu;
AutoQuality g_autoQuality;
PassTimes g_passTimes; // empty: OpenTMF gives plugins no GPU time per pass

// --- the package folder (thumbnails) -----------------------------------------------------------------------------------
std::string packageFolder() {
#if defined(_WIN32)
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&packageFolder), &module))
        return std::string();
    wchar_t path[MAX_PATH * 2] = {};
    const DWORD n = GetModuleFileNameW(module, path, MAX_PATH * 2);
    if (!n) return std::string();
    return fs::path(path).parent_path().u8string();
#else
    Dl_info info = {};
    if (!dladdr(reinterpret_cast<void*>(&packageFolder), &info) || !info.dli_fname) return std::string();
    return fs::path(info.dli_fname).parent_path().string();
#endif
}

std::string g_packFolder;

// Preset pictures as host textures: the built-in ones from the package's thumbnails/ (TMVS: resources 200+, the preset's
// index, thumbnails/thumbnails.rc), yours from <name>.jpg next to your .ini.
struct Picture {
    uint64_t texture = 0;
    bool tried = false;
};
std::map<std::string, Picture> g_pictures;

ImTextureID picture(const std::string& preset) {
    Picture& p = g_pictures[preset];
    if (!p.tried) {
        p.tried = true;
        const int b = builtInIndex(preset);
        std::string file;
        if (b >= 0) {
            std::string slug = kBuiltIn[b].slug;
            std::replace(slug.begin(), slug.end(), '-', '_'); // golden-hour -> thumbnails/golden_hour.jpg
            file = g_packFolder + "/thumbnails/" + slug + ".jpg";
        } else {
            file = g_config.presetPicture(preset);
        }
        int w = 0, h = 0;
        std::vector<unsigned char> rgba;
        if (g_o && g_o->create_texture_rgba && thumbs::decodeFile(file, 480, rgba, w, h))
            p.texture = g_o->create_texture_rgba(g_p, static_cast<uint32_t>(w), static_cast<uint32_t>(h), rgba.data());
    }
    return static_cast<ImTextureID>(p.texture);
}

// --- the LUT list in the host's order (crates/tmf-plugins shader.rs: the pack's, then <data>/luts/*.cube sorted) ---------
void scanLuts() {
    g_menu.luts.assign(kPackLuts, kPackLuts + kPackLutCount);
    std::vector<std::string> user;
    std::error_code ec;
    for (fs::directory_iterator it(fs::u8path(g_menu.dataFolder + "/luts"), ec), end; !ec && it != end; it.increment(ec)) {
        std::string ext = it->path().extension().string();
        for (char& c : ext) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        if (ext == ".cube") user.push_back(it->path().filename().u8string());
    }
    std::sort(user.begin(), user.end());
    g_menu.luts.insert(g_menu.luts.end(), user.begin(), user.end());
}

int lutIndex() {
    if (g_config.lutFile.empty()) return -1;
    for (size_t i = 0; i < g_menu.luts.size(); i++) {
        if (g_menu.luts[i] == g_config.lutFile) return static_cast<int>(i);
    }
    return -1;
}

// --- the look on the host --------------------------------------------------------------------------------------------------
struct Sync {
    bool lookSent = false;
    std::string look, level;      // what the host got last
    bool valid[kFieldCount] = {}; // pushed[i] is what the host has
    float pushed[kFieldCount][3] = {};
    int lut = -2;
    float lutAmount = -1.0f;
    int enabled = -1;
    int debugView = -1;
    int frames = 0;
    std::string seenLook, seenLevel; // shader_get_look last frame
    int seenAuto = -1;
};
Sync g_sync;

void invalidateParams() {
    for (bool& v : g_sync.valid) v = false;
    g_sync.lut = -2;
    g_sync.lutAmount = -1.0f;
    g_sync.enabled = -1;
    g_sync.debugView = -1;
}

// The look the host loads: "" = its own pick per mood (plugin.json looks.per_mood: vibrant, golden-hour, night) while ours
// is the same; else the shown look's name. Our params follow in any case, so the file only decides what get_look reports
// and the first frame after a map load, before this plugin's frame runs.
std::string hostLookName() {
    const Config& c = g_config;
    static const char* const kPackMood[] = {"Vibrant", "Golden Hour", "Night"};
    if (c.autoMood && !c.manualPick && !c.mapLookActive() && c.previewPreset.empty() && c.mood != Mood::Unknown &&
        c.preset == c.moodPreset[static_cast<int>(c.mood)] && c.preset == kPackMood[static_cast<int>(c.mood)])
        return std::string();
    return c.shownLookName();
}

bool hasSetLook() {
    return OTMF_HAS(OtmfHostApi, g_o, shader_get_look) && g_o->shader_set_look && g_o->shader_get_look;
}

void logLine(int32_t level, const std::string& text) {
    if (g_o && g_o->log) g_o->log(g_p, level, text.c_str());
}

// False while the host has no shader for us (NOT_SUPPORTED): tried again next frame.
bool sendLook() {
    const std::string look = hostLookName();
    const std::string level = intensitySlug(g_config.intensity);
    if (g_sync.lookSent && look == g_sync.look && level == g_sync.level) return true;
    OtmfResult r;
    if (hasSetLook()) {
        // A fixed look with its level; "" (auto) with the level too, which the host keeps for the mood's look.
        r = g_o->shader_set_look(g_p, look.c_str(), level.c_str());
        if (r == OTMF_ERR_INVALID_ARG && !look.empty()) r = g_o->shader_set_look(g_p, look.c_str(), nullptr); // no such level
    } else {
        // ABI 1.0: the file by name; the host then has no auto, our pick is the file.
        const std::string name = look.empty() ? g_config.shownLookName() : look;
        if (!g_o->shader_load_look) return true;
        r = g_o->shader_load_look(g_p, (name + "-" + level).c_str());
        if (r == OTMF_ERR_INVALID_ARG) r = g_o->shader_load_look(g_p, name.c_str());
    }
    if (r == OTMF_ERR_NOT_SUPPORTED) return false;
    if (r != OTMF_OK)
        logLine(OTMF_LOG_INFO, "look \"" + look + "\" " + level + ": no file (" + std::to_string(static_cast<int>(r)) + "), the params carry it");
    g_sync.lookSent = true;
    g_sync.look = look;
    g_sync.level = level;
    invalidateParams(); // a look file sets every param it has
    return true;
}

// shader_get_look: the host switched its look by itself (auto: a new mood) and set its params from the file.
void watchHostLook() {
    if (!hasSetLook()) return;
    char look[128] = {}, level[32] = {};
    int32_t autoLook = 0;
    if (g_o->shader_get_look(g_p, look, sizeof(look), level, sizeof(level), &autoLook) != OTMF_OK) return;
    g_menu.hostLook = look;
    g_menu.hostLevel = level;
    g_menu.hostAuto = autoLook != 0;
    g_menu.hostLookKnown = true;
    if (g_sync.seenLook != look || g_sync.seenLevel != level || g_sync.seenAuto != autoLook) {
        if (g_sync.seenAuto != -1) invalidateParams();
        g_sync.seenLook = look;
        g_sync.seenLevel = level;
        g_sync.seenAuto = autoLook;
    }
}

// False only for NOT_SUPPORTED (no shader yet). Other errors (a key the pack does not have) are logged once.
bool pushParam(const char* key, PackType type, const float* v) {
    OtmfResult r = OTMF_OK;
    switch (type) {
        case kPackFloat: r = g_o->shader_set_float(g_p, key, v[0]); break;
        case kPackInt: r = g_o->shader_set_int(g_p, key, static_cast<int32_t>(std::lround(v[0]))); break;
        case kPackVec4: {
            const float x[4] = {v[0], v[1], v[2], 1.0f};
            r = g_o->shader_set_vec4(g_p, key, x);
            break;
        }
        default: return true;
    }
    if (r == OTMF_ERR_NOT_SUPPORTED) return false;
    if (r != OTMF_OK) {
        static std::vector<std::string> s_logged;
        if (std::find(s_logged.begin(), s_logged.end(), key) == s_logged.end()) {
            s_logged.push_back(key);
            logLine(OTMF_LOG_WARN, std::string("param ") + key + " not set (" + std::to_string(static_cast<int>(r)) + ")");
        }
    }
    return true;
}

void syncHost() {
    if (!g_o || !g_o->shader_set_float || !g_o->shader_set_int || !g_o->shader_set_vec4) return;
    if (!sendLook()) return;
    watchHostLook();
    Look s = g_config.shownLook();
    applyAntiAliasing(s); // settings.h:262: the copy the frame renders with
    g_autoQuality.apply(s); // only in this copy, the settings stay (plugin.cpp:6212)
    // Every 120 frames all of it again: cheap, and undoes whatever else changed the host's values.
    if (++g_sync.frames % 120 == 0) invalidateParams();
    for (int i = 0; i < kFieldCount; i++) {
        const FieldDef& f = kFields[i];
        if (!f.inPack) continue;
        if (support(f) == Support::Locked && lockedValue(f) >= 0.0f) s.v[i][0] = lockedValue(f);
        if (g_sync.valid[i] && !std::memcmp(g_sync.pushed[i], s.v[i], sizeof(s.v[i]))) continue;
        if (!pushParam(f.key, f.packType, s.v[i])) return;
        std::memcpy(g_sync.pushed[i], s.v[i], sizeof(s.v[i]));
        g_sync.valid[i] = true;
    }
    const int lut = lutIndex();
    if (lut != g_sync.lut) {
        if (g_o->shader_set_int(g_p, "Lut", lut) == OTMF_ERR_NOT_SUPPORTED) return;
        g_sync.lut = lut;
    }
    if (g_config.lutAmount != g_sync.lutAmount) {
        if (g_o->shader_set_float(g_p, "LutAmount", g_config.lutAmount) == OTMF_ERR_NOT_SUPPORTED) return;
        g_sync.lutAmount = g_config.lutAmount;
    }
    // Effects on/off (F7): the pack's passes, and tmvs.Enabled for the host's own TMVS parts.
    const int enabled = g_config.enabled ? 1 : 0;
    if (enabled != g_sync.enabled) {
        if (g_o->shader_set_int(g_p, "Enabled", enabled) == OTMF_ERR_NOT_SUPPORTED) return;
        if (g_o->shader_set_enabled) {
            for (const char* pass : kPasses) g_o->shader_set_enabled(g_p, pass, enabled);
        }
        g_sync.enabled = enabled;
    }
    if (g_menu.debugView != g_sync.debugView) {
        if (g_o->shader_set_int(g_p, "DebugView", g_menu.debugView) == OTMF_ERR_NOT_SUPPORTED) return;
        g_sync.debugView = g_menu.debugView;
    }
    g_menu.shaderAttached = true;
}

// --- the map --------------------------------------------------------------------------------------------------------------
std::string g_mapUid;

void readMap() {
    if (!g_o || !g_o->current_map) return;
    const OtmfMapInfo* map = g_o->current_map(g_p);
    if (!map) return;
    // plugin.cpp: the map opens, its comments may carry an Author's Shader, then its mood picks the preset.
    g_mapUid = map->uid ? map->uid : "";
    g_config.onMapOpen(g_mapUid);
    g_config.onMapComments(OTMF_HAS(OtmfMapInfo, map, comments) && map->comments ? map->comments : "");
    g_config.onMoodDetected(moodFromHost(OTMF_HAS(OtmfMapInfo, map, mood) ? map->mood : nullptr));
}

// --- the window, the entry under Mods, hotkeys --------------------------------------------------------------------------
// OpenTMF ABI 1.1 addition (announced 21.12.2026, not in the c230475 header yet): the plugin holds the keyboard while its
// window is open; every key then goes to ImGui, Esc never to the game. Read past the end of OtmfHostApi only when the
// host's table says it is that long (the size rule), as OTMF_HAS does.
struct OtmfHostApiNext {
    OtmfHostApi base;
    OtmfResult (*capture_keyboard)(OtmfPluginHandle plugin, int32_t on);
};
static_assert(offsetof(OtmfHostApiNext, capture_keyboard) == sizeof(OtmfHostApi), "capture_keyboard follows OtmfHostApi");

OtmfResult (*captureKeyboardFn())(OtmfPluginHandle, int32_t) {
    if (!g_o || g_o->size < offsetof(OtmfHostApiNext, capture_keyboard) + sizeof(void*)) return nullptr;
    return reinterpret_cast<const OtmfHostApiNext*>(g_o)->capture_keyboard;
}

bool g_captured = false;
void holdKeyboard(bool on) {
    auto fn = captureKeyboardFn();
    if (!fn || on == g_captured) return;
    if (fn(g_p, on ? 1 : 0) == OTMF_OK || !on) g_captured = on;
    g_menu.keyboardCaptured = g_captured;
}

void HORIZON_CALL drawModsEntry(void*) {
    if (!g_ui || !g_running) return;
    drawModsPage(g_menu);
}

int32_t g_effectsKey = -1, g_menuKey = -1;

void onEffectsKey(void*) {
    if (!g_running) return;
    g_config.enabled = !g_config.enabled;
    g_config.markDirty();
}

// F8: the menu window on / off (overlay.cpp:431).
void onMenuKey(void*) {
    if (g_running) g_menu.showOverlay = !g_menu.showOverlay;
}

void keyTexts() {
    if (!g_o || !g_o->hotkey_text) return;
    if (g_effectsKey >= 0) {
        const char* t = g_o->hotkey_text(g_p, g_effectsKey);
        if (t) g_menu.effectsKey = *t ? t : "-";
    }
    if (g_menuKey >= 0) {
        const char* t = g_o->hotkey_text(g_p, g_menuKey);
        if (t) g_menu.menuKey = *t ? t : "-";
    }
}

double g_clock = 0.0;

void logSink(const char* text) {
    if (g_o && g_o->log) g_o->log(g_p, OTMF_LOG_INFO, text);
}

// Photo mode, a screenshot, a frame of a video: no windows of ours, and no auto quality decision.
bool capturing() {
    if (g_o && g_o->host_flags && (g_o->host_flags() & (OTMF_HOST_FLAG_CAPTURE | OTMF_HOST_FLAG_PHOTO))) return true;
    return g_o && g_o->video_frame && g_o->video_frame();
}

} // namespace

// Auto quality, once a frame after the drawing; its reductions go out with the next syncHost. Frames without focus, of a
// load, of photo mode or a video are not measured: the gap starts its waiting time as in TMVS.
void hzot_on_frame(const OtmfFrameInfo* frame) {
    if (!g_running || !frame) return;
    if ((frame->flags & (OTMF_FRAME_BACKGROUND | OTMF_FRAME_LOADING)) || capturing()) return;
    g_autoQuality.onFrame(seconds(), race::shaded(), g_passTimes, g_config.settings, g_config.enabled);
    g_menu.autoQualityReduced = g_autoQuality.reducedCount() ? g_autoQuality.summary() : nullptr;
}

extern "C" {

HORIZON_EXPORT const HorizonPluginInfo* HORIZON_CALL HorizonPlugin_Info(void) {
    static const HorizonPluginInfo info = {HORIZON_ABI,
                                           "tmvs-look",
                                           "TM Vibrant Shaders: Look",
                                           TMVS_VERSION,
                                           HORIZON_GAME_ALL,
                                           HORIZON_CAP_OVERLAY | HORIZON_CAP_GAME_EVENTS, // pages are MENU_PAGE panels (no draw_menu)
                                           HORIZON_FLAG_ONLINE_OK | HORIZON_FLAG_LIVE_TOGGLE,
                                           "cheatoskar",
                                           "The TMVS menu: presets, Intensity, presets per map type and every setting.",
                                           HORIZON_ABI_MINOR};
    return &info;
}

HORIZON_EXPORT int32_t HORIZON_CALL HorizonPlugin_Init(const HorizonHostApi* h) {
    if (!h || h->abi != HORIZON_ABI) return 1;
    g_o = hzot::host();
    g_p = hzot::plugin();
    g_ui = horizon_imgui_attach(h);
    g_sync = Sync();
    g_pictures.clear();
    g_packFolder = packageFolder();
    g_config = Config();
    g_config.load(g_store);
    g_menu = MenuContext();
    g_menu.h = h;
    g_menu.config = &g_config;
    g_menu.picture = &picture;
    g_menu.dataFolder = g_store.dataFolder();
    g_menu.version = TMVS_VERSION;
    setLogSink(&logSink);
    g_autoQuality = AutoQuality();
    race::attach(g_o, g_p);
    misc::boot(g_config, h);
    g_running = true;
    scanLuts();
    h->subscribe(h->plugin, HORIZON_EVENT_BIT(HORIZON_EVENT_MAP_LOADED) | HORIZON_EVENT_BIT(HORIZON_EVENT_MENU_ENTERED) |
                                HORIZON_EVENT_BIT(HORIZON_EVENT_RACE_START) | HORIZON_EVENT_BIT(HORIZON_EVENT_RESPAWN) |
                                HORIZON_EVENT_BIT(HORIZON_EVENT_FINISH));
    // The pages are in the window (F8); under Mods one short entry opens it (OpenTMF's Mods tab strip has no room for
    // eleven page names).
    if (ck::abiAtLeast(h, 2) && h->register_panel) {
        HorizonPanelDef d = {};
        d.size = sizeof(d);
        d.key = "look";
        d.title = "TMVS";
        d.icon = HZ_ICON_SLIDERS_HORIZONTAL;
        d.flags = HORIZON_PANEL_MENU_PAGE;
        d.draw = &drawModsEntry;
        h->register_panel(h->plugin, &d);
    }
    // F7 and F8 as in TMVS (src/keys.cpp:26 and the menu key). OpenTMF: plugin hotkeys come last in its input chain, in
    // the menu and in the race. The other TMVS keys (photo mode, capture) wait for host functions.
    if (g_o && g_o->register_hotkey) {
        g_effectsKey = g_o->register_hotkey(g_p, "effects", "Effects on/off", "F7", &onEffectsKey, nullptr);
        g_menuKey = g_o->register_hotkey(g_p, "menu", "TMVS menu", "F8", &onMenuKey, nullptr);
    }
    keyTexts();
    readMap();
    return 0;
}

HORIZON_EXPORT void HORIZON_CALL HorizonPlugin_Shutdown(void) {
    holdKeyboard(false);
    misc::shutdown();
    if (g_running && g_config.dirty()) g_config.save(g_store);
    g_running = false;
    race::attach(nullptr, nullptr);
    setLogSink(nullptr);
    if (g_o && g_o->release_texture) {
        for (auto& p : g_pictures) {
            if (p.second.texture) g_o->release_texture(g_p, p.second.texture);
        }
    }
    g_pictures.clear();
}

HORIZON_EXPORT void HORIZON_CALL HorizonPlugin_SetEnabled(int32_t enabled) {
    if (!enabled) {
        g_menu.showOverlay = false;
        holdKeyboard(false);
    }
    if (!enabled && g_running && g_config.dirty()) g_config.save(g_store);
}

HORIZON_EXPORT void HORIZON_CALL HorizonPlugin_OnEvent(const HorizonEvent* e) {
    if (!e || !g_running) return;
    race::onEvent(static_cast<uint32_t>(e->type), e->time_ms); // Horizon's event numbers are OpenTMF's
    if (e->type == HORIZON_EVENT_MAP_LOADED) {
        readMap();
    } else if (e->type == HORIZON_EVENT_MENU_ENTERED) {
        g_mapUid.clear();
        g_config.onMapOpen(std::string()); // config.cpp onMapOpen(""): the menus, a manual pick ends with the map
    }
}

// Every frame, menu open or not: the look on the host, the end of a hover preview, saving 1.5 s after a change.
HORIZON_EXPORT void HORIZON_CALL HorizonPlugin_DrawOverlay(void) {
    if (!g_running) return;
    g_clock = g_ui ? ImGui::GetTime() : g_clock + 1.0 / 60.0;
    if (g_ui) {
        holdKeyboard(g_menu.showOverlay);
        drawMenuWindow(g_menu);
        holdKeyboard(g_menu.showOverlay);
        endMenuFrame(g_menu);
        misc::Frame f;
        f.menuOpen = g_menu.showOverlay;
        f.hide = capturing();
        misc::draw(f);
    }
    syncHost();
    keyTexts();
    g_config.tick(g_store, g_clock);
}

#ifdef TMVS_TEST_HOOKS
// Test hooks for tests/fake_host_test.cpp (no ImGui frame there): the menu's actions without drawing.
HORIZON_EXPORT const char* tmvs_test_state(void) {
    static std::string s;
    s = "preset=" + g_config.preset + ";base=" + g_config.basePreset() + ";intensity=" + intensitySlug(g_config.intensity) +
        ";auto=" + (g_config.autoMood ? "1" : "0") + ";manual=" + (g_config.manualPick ? "1" : "0") +
        ";mood=" + moodName(g_config.mood) + ";hostlook=" + hostLookName() + ";enabled=" + (g_config.enabled ? "1" : "0");
    return s.c_str();
}
HORIZON_EXPORT void tmvs_test_select(const char* preset) { g_config.selectPreset(preset); }
HORIZON_EXPORT void tmvs_test_level(int32_t level) { g_config.setIntensity(static_cast<Intensity>(level)); }
HORIZON_EXPORT void tmvs_test_edit(const char* key, float value) {
    const int i = fieldIndex(key);
    if (i < 0) return;
    g_config.settings.v[i][0] = value;
    g_config.markDirty();
    if (!isMachineSetting(kFields[i])) g_config.lookEdited();
}
HORIZON_EXPORT void tmvs_test_reset(void) { g_config.revertToBase(); }
HORIZON_EXPORT void tmvs_test_auto(int32_t on) {
    g_config.autoMood = on != 0;
    if (on) g_config.resumeMoodPresets();
    g_config.markDirty();
}
HORIZON_EXPORT void tmvs_test_effects_key(void) { onEffectsKey(nullptr); }
HORIZON_EXPORT int32_t tmvs_test_window_open(void) { return g_menu.showOverlay ? 1 : 0; }
HORIZON_EXPORT void tmvs_test_page(int32_t page) { g_config.setValue("General.MenuPage", static_cast<float>(page)); }
HORIZON_EXPORT void tmvs_test_full(int32_t on) { g_config.setValue("General.MenuFull", on ? 1.0f : 0.0f); }
// The picture of every built-in preset from the package folder: the number that loaded.
HORIZON_EXPORT int32_t tmvs_test_pictures(void) {
    int32_t n = 0;
    for (int i = 0; i < kPresetCount; i++) n += picture(kBuiltIn[i].name) ? 1 : 0;
    return n;
}
HORIZON_EXPORT void tmvs_test_frame(double seconds) {
    g_clock = seconds;
    syncHost();
    g_config.tick(g_store, g_clock);
}
HORIZON_EXPORT void tmvs_test_value(const char* key, float value) { g_config.setValue(key, value); }
HORIZON_EXPORT int32_t tmvs_test_reduced(void) { return g_autoQuality.reducedCount(); }
HORIZON_EXPORT const char* tmvs_test_summary(void) { return g_autoQuality.summary(); }
#endif // TMVS_TEST_HOOKS

} // extern "C"
