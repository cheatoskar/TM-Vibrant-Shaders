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
#include "clips_host.h"
#include "horizon_imgui.h"
#include "horizon_ui/ckui.h"
#include "gpu_passes.h"
#include "menu_pages.h"
#include "misc.h"
#include "photo.h"
#include "plugin_log.h"
#include "race.h"
#include "thumbs.h"
#include "tmvs_model.h"
#include "tmvs_ui.h"

#if defined(_WIN32)
#include <windows.h>
#include <shellapi.h>
#else
#include <dlfcn.h>
#endif

#ifndef TMVS_VERSION
#define TMVS_VERSION "2.3.0"
#endif

namespace fs = std::filesystem;
using namespace tmvs;

#ifdef TMVS_TEST_HOOKS
namespace tmvs { // menu_pages.cpp
std::string testCardLine(MenuContext& m, const char* name);
bool testPopup(MenuContext& m, const char* name, const char* line);
double testCardRead(const char* name);
} // namespace tmvs
#endif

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

double g_clock = 0.0;
void logLine(int32_t level, const std::string& text);
HostStore g_store;
Config g_config;
MenuContext g_menu;
AutoQuality g_autoQuality;
GpuPasses g_gpuPasses; // gpu_times for auto quality

// --- the package folder (thumbnails) -----------------------------------------------------------------------------------
std::string libraryFolder() {
#if defined(_WIN32)
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&libraryFolder), &module))
        return std::string();
    wchar_t path[MAX_PATH * 2] = {};
    const DWORD n = GetModuleFileNameW(module, path, MAX_PATH * 2);
    if (!n) return std::string();
    return fs::path(path).parent_path().u8string();
#else
    Dl_info info = {};
    if (!dladdr(reinterpret_cast<void*>(&libraryFolder), &info) || !info.dli_fname) return std::string();
    return fs::path(info.dli_fname).parent_path().string();
#endif
}

// Where the package's files are. On Android the library runs from a copy in the app's private storage that has no other
// file of the package (PLUGIN-API 6.10): then <data>/plugins/<id>, the only folder OpenTMF takes a package from.
std::string packageFolder() {
    const std::string own = libraryFolder();
    std::error_code ec;
    if (fs::exists(fs::u8path(own + "/plugin.json"), ec)) return own;
    const OtmfGameInfo* game = g_o && g_o->game_info ? g_o->game_info() : nullptr;
    if (game && OTMF_HAS(OtmfGameInfo, game, plugins_folder) && game->plugins_folder && *game->plugins_folder) {
        const std::string installed = std::string(game->plugins_folder) + "/tmvs-look";
        if (fs::exists(fs::u8path(installed + "/plugin.json"), ec)) return installed;
    }
    return own;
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

// A preset's picture changed (taken again, deleted): read it anew when it is drawn next. The host lets the texture go at
// the end of the frame.
void forgetPicture(const std::string& preset) {
    const auto it = g_pictures.find(preset);
    if (it == g_pictures.end()) return;
    if (it->second.texture && g_o && g_o->release_texture) g_o->release_texture(g_p, it->second.texture);
    g_pictures.erase(it);
}

// "Update picture" and a new preset's picture (capture_view, ABI 1.1): the game's view without HUD and menus, twice the
// size and averaged down, as TMVS does (thumbnails.cpp:191).
bool canPicture() { return OTMF_HAS(OtmfHostApi, g_o, capture_view) && g_o->capture_view; }

std::string g_pictureName; // the preset whose picture is on its way, "" none
double g_pictureRetry = 0.0;

#ifdef TMVS_TEST_HOOKS
bool g_viewThrows = false;
#endif

void takeView(const OtmfViewImage* image) {
    const std::string name = g_pictureName;
    g_pictureName.clear();
    if (name.empty() || !image || name != g_config.pictureRequest()) return;
    if (image->result == OTMF_ERR_WRONG_STATE) return; // the map closed meanwhile: with the next one
#ifdef TMVS_TEST_HOOKS
    if (g_viewThrows) throw std::bad_alloc();
#endif
    const bool ok = image->result == OTMF_OK && image->rgba &&
                    thumbs::writeThumbnail(g_config.presetPicture(name), static_cast<const unsigned char*>(image->rgba), static_cast<int>(image->width),
                                           static_cast<int>(image->height), static_cast<int>(image->row_bytes));
    g_config.pictureTaken();
    if (ok) forgetPicture(name);
    logLine(ok ? OTMF_LOG_INFO : OTMF_LOG_WARN, "preset picture " + std::string(ok ? "saved" : "failed") + ": " + name);
}

// OpenTMF calls this one itself, past the adapter's guard: no exception may leave it (PLUGIN-API 6.6). A picture less.
void onView(void*, const OtmfViewImage* image) {
    try {
        takeView(image);
    } catch (...) {
        g_pictureName.clear();
        g_config.pictureTaken();
        if (g_o && g_o->log) g_o->log(g_p, OTMF_LOG_WARN, "preset picture failed: out of memory");
    }
}

void takePicture() {
    if (!canPicture() || !g_pictureName.empty() || !g_config.pictureDue() || g_clock < g_pictureRetry) return;
    g_pictureName = g_config.pictureRequest();
    const OtmfResult r = g_o->capture_view(g_p, thumbs::kThumbWidth * 2, thumbs::kThumbHeight * 2, &onView, nullptr);
    if (r == OTMF_OK) return;
    g_pictureName.clear();
    g_pictureRetry = g_clock + 0.5; // no map open yet (WRONG_STATE) or another one under way (BUSY): it waits, as in TMVS
    if (r != OTMF_ERR_WRONG_STATE && r != OTMF_ERR_BUSY) {
        g_config.pictureTaken();
        logLine(OTMF_LOG_WARN, "preset picture not taken (" + std::to_string(static_cast<int>(r)) + ")");
    }
}

// The GPU time of each effect (gpu_times, ABI 1.1). Asking switches the measurement on, so only a page or the help panel
// that shows it asks, once a frame.
const cost::Times* gpuTimes() {
    static cost::Times s_times;
    static int s_frame = -1;
    static bool s_ok = false;
    if (!OTMF_HAS(OtmfHostApi, g_o, gpu_times) || !g_o->gpu_times) return nullptr;
    if (s_frame != ImGui::GetFrameCount()) {
        s_frame = ImGui::GetFrameCount();
        s_times = cost::Times();
        OtmfGpuTimes t = {};
        t.size = sizeof(t);
        s_ok = g_o->gpu_times(g_p, &t) == OTMF_OK;
        for (uint32_t i = 0; s_ok && t.passes && i < t.count; i++) cost::add(s_times, t.passes[i].name, t.passes[i].ms);
    }
    return s_ok ? &s_times : nullptr;
}

// "Set as Author's Shader" (engine.cpp:6276 currentMapComments, :6283 setCurrentMapComments).
bool mapComments(std::string& comments) {
    const OtmfMapInfo* map = g_o && g_o->current_map ? g_o->current_map(g_p) : nullptr;
    if (!map) return false;
    comments = OTMF_HAS(OtmfMapInfo, map, comments) && map->comments ? map->comments : "";
    return true;
}
bool setMapComments(const std::string& comments) { return g_o->set_map_comments(g_p, comments.c_str()) == OTMF_OK; }

// The host's answer once at the start (shader_host_key_known, ABI 1.1).
bool hostKeyKnown(const char* key) { return g_o->shader_host_key_known(g_p, key) != 0; }

// The environment mods OpenTMF finds itself (get_mod_packs, ABI 1.1). Its strings live until the next call: copied.
bool modPacks(std::vector<packs::Pack>& out) {
    std::vector<OtmfModPack> rows(64);
    int32_t n = g_o->get_mod_packs(g_p, rows.data(), static_cast<int32_t>(rows.size()));
    if (n > static_cast<int32_t>(rows.size())) {
        rows.resize(static_cast<size_t>(n));
        n = std::min(n, g_o->get_mod_packs(g_p, rows.data(), n));
    }
    for (int32_t i = 0; i < n; i++) {
        const OtmfModPack& r = rows[static_cast<size_t>(i)];
        if (r.environment && r.file) out.push_back(packs::fromFile(r.environment, r.file, r.path ? r.path : ""));
    }
    return true;
}

// The mod's icon (icon.png in the package): shrunk close to size once, the GPU does the rest.
ImTextureID headerIcon(int size) {
    Picture& p = g_pictures["\x01icon"];
    if (!p.tried) {
        p.tried = true;
        int w = 0, h = 0;
        std::vector<unsigned char> rgba;
        if (g_o && g_o->create_texture_rgba && thumbs::decodeFile(g_packFolder + "/icon.png", size * 3 / 2, rgba, w, h))
            p.texture = g_o->create_texture_rgba(g_p, static_cast<uint32_t>(w), static_cast<uint32_t>(h), rgba.data());
    }
    return static_cast<ImTextureID>(p.texture);
}

#if defined(_WIN32) && !defined(TMVS_TEST_HOOKS)
// TMVS' folder and link buttons (menu.cpp openLink). Only our own folders and our project's pages come here.
bool openTarget(const std::string& target) {
    if (target.rfind("https://", 0) != 0) {
        std::error_code ec;
        fs::create_directories(fs::u8path(target), ec);
    }
    const std::wstring wide = fs::u8path(target).wstring();
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}
#endif

// --- the LUT list in the host's order (crates/tmf-plugins shader.rs: the pack's, then <data>/luts/*.cube sorted) ---------
void scanLuts() {
    g_menu.luts.assign(kPackLuts, kPackLuts + kPackLutCount);
    std::vector<std::string> user;
    std::error_code ec;
    for (fs::directory_iterator it(fs::u8path(g_menu.dataFolder + "/luts"), ec), end; !ec && it != end; it.increment(ec)) {
        std::string ext = it->path().extension().u8string(); // string() throws on a name outside the code page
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
    float photo[7] = {-1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f};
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
    for (float& v : g_sync.photo) v = -1.0f;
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
    if (s.i(F_AntiAliasing) < 1) s[F_MSAASamples] = 0.0f; // plugin.cpp:1962: no MSAA with anti-aliasing off
    // Auto quality lowers only this copy, the settings stay (plugin.cpp:6212). Not in the menus: OpenTMF's video export starts
    // there with the values the host has, and TMVS exports without auto quality.
    if (race::shaded()) g_autoQuality.apply(s);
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
    // Photo mode (config.h:139-145): OpenTMF runs it itself (F6), these are its settings.
    const struct {
        const char* param;
        const char* key;
        float fallback;
        PackType type;
    } settings[] = {{"PhotoAuto", "General.PhotoAuto", 0.0f, kPackInt},       {"PhotoHideHud", "General.PhotoHideHud", 1.0f, kPackInt},
                 {"PhotoHideCar", "General.PhotoHideCar", 0.0f, kPackInt}, {"PhotoTiles", "General.PhotoTiles", 2.0f, kPackInt},
                 {"SplitPhotoLabels", "General.SplitPhotoLabels", 1.0f, kPackInt},
                 {"MapFileNames", "General.MapFileNames", 1.0f, kPackInt},
                 {"PhotoDof", "General.PhotoDof", 0.5f, kPackFloat}};
    for (int i = 0; i < 7; i++) {
        const bool aperture = i == 6;
        // While the mode is on, the panel and the wheel change OpenTMF's own aperture (photo.cpp). The param a frame
        // later would take a step of the wheel back.
        if (aperture && photo::holdsAperture()) continue;
        const float v = g_config.value(settings[i].key, settings[i].fallback);
        if (v == g_sync.photo[i]) continue;
        if (!pushParam(settings[i].param, settings[i].type, &v)) return;
        g_sync.photo[i] = v;
        if (aperture) photo::apertureSent();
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

// plugin.cpp:7955: back in the menus an Author's Shader ends with its map, your own look is back.
void closeMap() {
    g_mapUid.clear();
    g_config.onMapOpen(std::string());
    g_config.onMapComments(std::string());
}

// The track editor sends no MAP_LOADED: a map opened there counts as a loaded one too (TMVS: engine::mapLoads), so its
// Author's Shader and the preset for its mood are on. Later changes of its comments are not read, as in TMVS.
bool g_editorMap = false;
void watchEditor() {
    if (!g_o || !g_o->get_game_state || !g_o->current_map) return;
    const bool map = g_o->get_game_state() == OTMF_STATE_EDITOR && g_o->current_map(g_p) != nullptr;
    if (map == g_editorMap) return;
    g_editorMap = map;
    if (map) readMap();
    else if (!g_o->current_map(g_p)) closeMap();
}

// --- the window, the entry under Mods, hotkeys --------------------------------------------------------------------------
// capture_keyboard (ABI 1.1, PLUGIN-API 5.2): every key goes to ImGui, Esc never to the game, and OpenTMF shows ImGui's
// pointer in a race (it does not count windows from draw_overlay for that). Held while the menu window is open. A page's
// own window that stays with the menu closed holds it only while the pointer is over it, as TMVS shows its pointer there
// (overlay.cpp:1043): held all the time, the game would never get Esc. Photo mode's panel and bar the same.
bool g_captured = false;
void holdKeyboard() {
    const bool on = g_running && g_ui && (g_menu.showOverlay || ((g_menu.windowsKept || photo::drawn()) && ImGui::GetIO().WantCaptureMouse));
    if (on != g_captured && OTMF_HAS(OtmfHostApi, g_o, capture_keyboard) && g_o->capture_keyboard) {
        if (g_o->capture_keyboard(g_p, on ? 1 : 0) == OTMF_OK || !on) g_captured = on;
    }
    g_menu.keyboardCaptured = g_captured;
}
// OpenTMF frees it itself when the plugin is switched off, disabled or stopped: what we think we hold starts over.
void forgetKeyboard() {
    g_captured = false;
    g_menu.keyboardCaptured = false;
}

void HORIZON_CALL drawModsEntry(void*) {
    if (!g_ui || !g_running) return;
    drawModsPage(g_menu);
}

int32_t g_effectsKey = -1, g_menuKey = -1, g_panelKey = -1;
int32_t g_saveKey = -1, g_lastRunKey = -1, g_runSoFarKey = -1; // the clips' (src/clips/settings.h:39-41)

void onEffectsKey(void*) {
    if (!g_running) return;
    g_config.enabled = !g_config.enabled;
    g_config.markDirty();
}

// F8: the menu window on / off (overlay.cpp:431).
void onMenuKey(void*) {
    if (g_running) g_menu.showOverlay = !g_menu.showOverlay;
}

// Ctrl+F6: photo mode's panel (keys.cpp:33). OpenTMF has the mode's other keys.
void onPanelKey(void*) {
    if (g_running) photo::togglePanel();
}
void onSaveKey(void*) {
    if (g_running) clips::run(clips::Action::SaveLast);
}
void onLastRunKey(void*) {
    if (g_running) clips::run(clips::Action::SaveLastRun);
}
void onRunSoFarKey(void*) {
    if (g_running) clips::run(clips::Action::SaveRunSoFar);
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
    if (g_panelKey >= 0) {
        const char* t = g_o->hotkey_text(g_p, g_panelKey);
        if (t) g_menu.panelKey = *t ? t : "-";
    }
    const std::pair<int32_t, std::string*> clipKeys[] = {{g_saveKey, &g_menu.saveKey}, {g_lastRunKey, &g_menu.lastRunKey}, {g_runSoFarKey, &g_menu.runSoFarKey}};
    for (const auto& k : clipKeys) {
        const char* t = k.first >= 0 ? g_o->hotkey_text(g_p, k.first) : nullptr;
        if (t) *k.second = *t ? t : "-";
    }
}


void logSink(const char* text) {
    if (g_o && g_o->log) g_o->log(g_p, OTMF_LOG_INFO, text);
}

bool videoFrame() { return g_o && g_o->video_frame && g_o->video_frame(); }

// Our menu open: OpenTMF's widgets, bar and toasts leave the screen, as Horizon's do for TMVS (plugin.cpp:8021, the photo
// flag). Not while OpenTMF's own menu is open.
bool g_widgetsOff = false;     // our photo flag is on
bool g_widgetsWereOff = false; // ... when OpenTMF drew its widgets last (after draw_overlay)
void hideWidgets(bool on) {
    if (!OTMF_HAS(OtmfHostApi, g_o, set_host_flag) || !g_o->set_host_flag) return;
    g_o->set_host_flag(g_p, OTMF_HOST_FLAG_PHOTO, on ? 1 : 0);
    g_widgetsOff = on;
}
void followMenu() {
    const bool theirs = g_o && g_o->menu_open && g_o->menu_open();
    const bool on = g_running && g_ui && g_menu.showOverlay && !theirs && !misc::needsWidget();
    if (on != g_widgetsOff) hideWidgets(on);
}

// The host flags without ours. host_flags is the sum of all plugins' and OpenTMF's own, so ours is taken off for the
// question: OpenTMF keeps the bits per plugin, answers at once, and hides by them only outside of our calls.
uint32_t othersFlags() {
    if (!g_o || !g_o->host_flags) return 0;
    if (!g_widgetsOff) return g_o->host_flags();
    hideWidgets(false);
    const uint32_t flags = g_o->host_flags();
    hideWidgets(true);
    return flags;
}

// Photo mode (OpenTMF 0.4.0's sets no host flag, a later one does), a screenshot, a frame of a video: no windows of the
// Misc page, and no auto quality decision. Our own menu is none of them.
bool capturing() {
    if (photo::state().active) return true;
    if (othersFlags() & (OTMF_HOST_FLAG_CAPTURE | OTMF_HOST_FLAG_PHOTO)) return true;
    return videoFrame();
}

} // namespace

// Auto quality, once a frame after the drawing; its reductions go out with the next syncHost. Frames without focus, of a
// load, of photo mode or a video are not measured: the gap starts its waiting time as in TMVS.
void hzot_on_frame(const OtmfFrameInfo* frame) {
    if (!g_running || !frame) return;
    if ((frame->flags & (OTMF_FRAME_BACKGROUND | OTMF_FRAME_LOADING)) || capturing()) return;
    const bool gameplay = race::shaded();
    g_gpuPasses.clear();
    // Asking switches OpenTMF's measurement on: only while auto quality works.
    if (g_config.settings.on(F_AutoQuality) && g_config.enabled && gameplay && OTMF_HAS(OtmfHostApi, g_o, gpu_times) && g_o->gpu_times) {
        OtmfGpuTimes t = {};
        t.size = sizeof(t);
        const OtmfResult r = g_o->gpu_times(g_p, &t);
        // NOT_SUPPORTED: a GPU without timestamps, TMVS' own path for it (one effect per decision, no check for the CPU).
        if (r != OTMF_ERR_NOT_SUPPORTED) {
            for (uint32_t i = 0; r == OTMF_OK && t.passes && i < t.count; i++) g_gpuPasses.add(t.passes[i].name, t.passes[i].ms);
            // It has timestamps but no times yet (measuring begins, the pack does not run): nothing to decide on.
            if (g_gpuPasses.times().totalTime() <= 0.0f) return;
        }
    }
    g_autoQuality.onFrame(seconds(), gameplay, g_gpuPasses.times(), g_config.settings, g_config.enabled);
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
    g_widgetsOff = g_widgetsWereOff = false;
    g_pictures.clear();
    g_packFolder = packageFolder();
    g_config = Config();
    g_config.load(g_store);
    g_menu = MenuContext();
    g_menu.h = h;
    g_menu.config = &g_config;
    g_menu.picture = &picture;
    g_menu.icon = &headerIcon;
    g_menu.canPicture = canPicture();
    g_pictureName.clear();
    g_editorMap = false;
    if (OTMF_HAS(OtmfHostApi, g_o, set_map_comments) && g_o->set_map_comments) {
        g_menu.mapComments = &mapComments;
        g_menu.setMapComments = &setMapComments;
    }
    askHostKeys(OTMF_HAS(OtmfHostApi, g_o, shader_host_key_known) && g_o->shader_host_key_known ? &hostKeyKnown : nullptr);
    if (OTMF_HAS(OtmfHostApi, g_o, get_mod_packs) && g_o->get_mod_packs) g_menu.modPacks = &modPacks;
    if (const OtmfGameInfo* game = g_o && g_o->game_info ? g_o->game_info() : nullptr) g_menu.userFolder = game->user_folder ? game->user_folder : "";
    ui::g_gpuTimes = &gpuTimes;
#if defined(_WIN32) && !defined(TMVS_TEST_HOOKS)
    g_menu.open = &openTarget;
#endif
    forgetKeyboard();
    g_menu.dataFolder = g_store.dataFolder();
    g_menu.version = TMVS_VERSION;
    setLogSink(&logSink);
    g_autoQuality = AutoQuality();
    race::attach(g_o, g_p);
    photo::attach(g_o, g_p, &g_config);
    misc::boot(g_config, h);
    clips::boot(g_config, clips::hostBridge(g_o, g_p));
    g_running = true;
    scanLuts();
    h->subscribe(h->plugin, HORIZON_EVENT_BIT(HORIZON_EVENT_MAP_LOADED) | HORIZON_EVENT_BIT(HORIZON_EVENT_MENU_ENTERED) |
                                HORIZON_EVENT_BIT(HORIZON_EVENT_RACE_START) | HORIZON_EVENT_BIT(HORIZON_EVENT_RESPAWN) |
                                HORIZON_EVENT_BIT(HORIZON_EVENT_CHECKPOINT) | HORIZON_EVENT_BIT(HORIZON_EVENT_FINISH));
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
    // the menu and in the race. Photo mode's keys are OpenTMF's own, but for the panel's: only where there is one.
    if (g_o && g_o->register_hotkey) {
        g_effectsKey = g_o->register_hotkey(g_p, "effects", "Effects on/off", "F7", &onEffectsKey, nullptr);
        g_menuKey = g_o->register_hotkey(g_p, "menu", "TMVS menu", "F8", &onMenuKey, nullptr);
        g_panelKey = photo::present() ? g_o->register_hotkey(g_p, "photo_panel", "Photo mode: panel on/off", "Ctrl+F6", &onPanelKey, nullptr) : -1;
        g_saveKey = g_lastRunKey = g_runSoFarKey = -1;
        if (clips::support() == clips::Support::Works) { // no keys that do nothing
            g_saveKey = g_o->register_hotkey(g_p, "clip-last-seconds", "Save last seconds", "F4", &onSaveKey, nullptr);
            g_lastRunKey = g_o->register_hotkey(g_p, "clip-last-run", "Save last run", "Ctrl+F4", &onLastRunKey, nullptr);
            g_runSoFarKey = g_o->register_hotkey(g_p, "clip-run-so-far", "Save run so far", "Ctrl+Shift+F4", &onRunSoFarKey, nullptr);
        }
    }
    keyTexts();
    readMap();
    return 0;
}

HORIZON_EXPORT void HORIZON_CALL HorizonPlugin_Shutdown(void) {
    g_menu.showOverlay = g_menu.windowsKept = false;
    if (g_running) {
        holdKeyboard();
        hideWidgets(false);
    }
    forgetKeyboard();
    misc::shutdown();
    clips::shutdown();
    photo::attach(nullptr, nullptr, nullptr);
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
    if (!enabled) g_menu.showOverlay = false;
    if (g_running) hideWidgets(false); // OpenTMF keeps the bit of a plugin that is off: it would count again when it is on
    g_widgetsWereOff = false;
    forgetKeyboard();
    g_pictureName.clear(); // the host does not call back a plugin that is off
    clips::forget();
    if (!enabled && g_running && g_config.dirty()) g_config.save(g_store);
}

HORIZON_EXPORT void HORIZON_CALL HorizonPlugin_OnEvent(const HorizonEvent* e) {
    if (!e || !g_running) return;
    race::onEvent(static_cast<uint32_t>(e->type), e->time_ms); // Horizon's event numbers are OpenTMF's
    if (e->type == HORIZON_EVENT_CHECKPOINT) clips::onCheckpoint(e->time_ms);
    // Another map or the menus: the widgets are back until a frame with our menu open says otherwise.
    if (g_widgetsOff && (e->type == HORIZON_EVENT_MAP_LOADED || e->type == HORIZON_EVENT_MENU_ENTERED)) hideWidgets(false);
    if (e->type == HORIZON_EVENT_MAP_LOADED) {
        misc::mapLoaded();
        readMap();
    } else if (e->type == HORIZON_EVENT_MENU_ENTERED) {
        closeMap();
    }
}

// Every frame, menu open or not: the look on the host, the end of a hover preview, saving 1.5 s after a change.
HORIZON_EXPORT void HORIZON_CALL HorizonPlugin_DrawOverlay(void) {
    if (!g_running) return;
    g_clock = g_ui ? ImGui::GetTime() : g_clock + 1.0 / 60.0;
    photo::update(g_clock);
    g_autoQuality.setPhoto(photo::state().active);
    clips::update();
    if (g_ui) {
        holdKeyboard();
        g_menu.hideWindows = photo::state().tiles > 0 || videoFrame();
        drawMenuWindow(g_menu);
        photo::draw(g_menu.h, g_menu.panelKey);
        holdKeyboard();
        endMenuFrame(g_menu);
        misc::Frame f;
        f.menuOpen = g_menu.showOverlay;
        f.hide = capturing();
        f.widgetsOff = g_widgetsWereOff;
        misc::draw(f);
        followMenu();
        g_widgetsWereOff = g_widgetsOff;
        // The clips' message also in photo mode, as in TMVS (overlay.cpp:1046), but in no picture.
        const bool shot = g_o && g_o->host_flags && (g_o->host_flags() & OTMF_HOST_FLAG_CAPTURE);
        if (!g_menu.hideWindows && !shot) drawClipToast();
    }
    watchEditor();
    syncHost();
    keyTexts();
    g_config.tick(g_store, g_clock);
    takePicture();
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
HORIZON_EXPORT bool tmvs_test_packs(std::vector<packs::Pack>& out) { return g_menu.modPacks && g_menu.modPacks(out); }
HORIZON_EXPORT const char* tmvs_test_share(void) {
    static std::string s;
    s = g_config.shareCode() + " " + g_config.mapTag();
    for (int i = 0; i < kFieldCount; i++) s += "," + formatValue(kFields[i], g_config.settings.v[i]);
    return s.c_str();
}
HORIZON_EXPORT int32_t tmvs_test_menu_page(void) { return static_cast<int32_t>(g_config.value("General.MenuPage", 0.0f)); }
HORIZON_EXPORT void tmvs_test_detach(int32_t page) { detachMenuPage(g_menu, page); }
HORIZON_EXPORT void tmvs_test_full(int32_t on) { g_config.setValue("General.MenuFull", on ? 1.0f : 0.0f); }
HORIZON_EXPORT int32_t tmvs_test_save(const char* name) { return g_config.saveUserPreset(name) ? 1 : 0; }
HORIZON_EXPORT void tmvs_test_request_picture(const char* name) { g_config.requestPicture(name); }
HORIZON_EXPORT void tmvs_test_view_throws(int32_t on) { g_viewThrows = on != 0; }
HORIZON_EXPORT bool tmvs_test_has_preset(const char* name) { return g_config.isUserPreset(name); }
HORIZON_EXPORT size_t tmvs_test_luts(void) { return g_menu.luts.size(); }
HORIZON_EXPORT const char* tmvs_test_card_line(const char* name) {
    static std::string s;
    s = testCardLine(g_menu, name);
    return s.c_str();
}
HORIZON_EXPORT bool tmvs_test_popup(const char* name, const char* line) { return testPopup(g_menu, name, line); }
HORIZON_EXPORT double tmvs_test_card_read(const char* name) { return testCardRead(name); }
HORIZON_EXPORT int32_t tmvs_test_picture(const char* name) { return picture(name) ? 1 : 0; }
HORIZON_EXPORT int32_t tmvs_test_authors_shader(void) { return setAuthorsShader(g_menu) ? 1 : 0; }
HORIZON_EXPORT void tmvs_test_value(const char* key, float v) { g_config.setValue(key, v); }
HORIZON_EXPORT void tmvs_test_text(const char* key, const char* v) { g_config.setText(key, v); }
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
HORIZON_EXPORT int32_t tmvs_test_reduced(void) { return g_autoQuality.reducedCount(); }
HORIZON_EXPORT const char* tmvs_test_summary(void) { return g_autoQuality.summary(); }
#endif // TMVS_TEST_HOOKS

} // extern "C"
