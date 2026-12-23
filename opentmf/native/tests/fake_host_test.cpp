// The tmvs-look plugin against a fake OpenTMF host that has the shader API: the pack's params with their types
// (plugin.json), the look files of opentmf/tmvs-look/looks and shader_set_look / shader_get_look as PLUGIN-API 8.4
// describes them (OpenTMF c15ad2d, crates/tmf-plugins/src/shader.rs). Settings live in a map that a "restart" keeps.
// Draws every menu page each frame with a real Dear ImGui context. Exit code 0 = passed.
#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#undef near
#undef far
#else
#include <dlfcn.h>
#endif

#include "misc_internal.h"
#include "opentmf_imgui.h"
#include "cost.h"
#include "opentmf_plugin.h"
#include "plugin_log.h"
#include "clips.h"
#include "menu_pages.h"
#include "packs.h"
#include "photo.h"
#include "shots.h"
#include "thumbs.h"
#include "tmvs_model.h"
#include "tmvs_ui.h"

extern "C" const OtmfPluginInfo* otmf_plugin_info(void);
extern "C" int32_t otmf_plugin_init(const OtmfHostApi* host, OtmfPluginCallbacks* out);
extern "C" const char* tmvs_test_state(void);
extern "C" void tmvs_test_select(const char* preset);
extern "C" void tmvs_test_level(int32_t level);
extern "C" void tmvs_test_edit(const char* key, float value);
extern "C" void tmvs_test_reset(void);
extern "C" void tmvs_test_auto(int32_t on);
extern "C" int32_t tmvs_test_window_open(void);
extern "C" void tmvs_test_page(int32_t page);
extern "C" bool tmvs_test_packs(std::vector<packs::Pack>& out);
extern "C" int32_t tmvs_test_menu_page(void);
extern "C" void tmvs_test_detach(int32_t page);
extern "C" void tmvs_test_full(int32_t on);
extern "C" int32_t tmvs_test_pictures(void);
extern "C" int32_t tmvs_test_reduced(void);
extern "C" const char* tmvs_test_summary(void);
extern "C" int32_t tmvs_test_save(const char* name);
extern "C" void tmvs_test_request_picture(const char* name);
extern "C" int32_t tmvs_test_picture(const char* name);
extern "C" void tmvs_test_view_throws(int32_t on);
extern "C" bool tmvs_test_has_preset(const char* name);
extern "C" size_t tmvs_test_luts(void);
extern "C" const char* tmvs_test_card_line(const char* name);
extern "C" bool tmvs_test_popup(const char* name, const char* line);
extern "C" double tmvs_test_card_read(const char* name);
extern "C" int32_t tmvs_test_authors_shader(void);
extern "C" void tmvs_test_value(const char* key, float v);
extern "C" void tmvs_test_text(const char* key, const char* v);
extern "C" const char* tmvs_test_share(void);

namespace fs = std::filesystem;
using namespace tmvs;

namespace {

int g_failures = 0;
void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
}

OtmfPluginHandle const kHandle = reinterpret_cast<OtmfPluginHandle>(0x5678);
std::vector<std::string> g_log;
std::map<std::string, std::string> g_settings; // the plugin's settings file: kept over a restart
std::string g_data;                            // <data>/plugins/data/tmvs-look
std::vector<OtmfPanelDef> g_panels;
bool g_noPanels = false;                 // register_panel refuses
ImVec2 g_widget(1500.0f, 400.0f), g_widgetSize; // where OpenTMF has put a HUD panel, and its size
bool g_widgetHidden = false;             // hidden in OpenTMF's layout
int g_widgetTab = 0;                     // hidden, its tab is open: 1 in the Mods menu (ui_menu.cpp drawPluginBody), 2 in the plugin's free window (drawWindowBody)
ImVec2 g_widgetTabText;                  // the size of what it drew there last
float g_widgetScale = 1.0f;              // its size there (panels.cpp drawBody: the style's scale and the font, while it is drawn)
struct Hotkey {
    std::string action, key;
    OtmfCallback cb;
    void* user;
};
std::vector<Hotkey> g_hotkeys;
std::vector<std::string> g_opened;
uint32_t g_subscribed = 0;
int g_textures = 0;
bool g_keepPixels = false; // --shots: the pictures are drawn
OtmfStyle g_style = {};
OtmfUiMetrics g_metrics = {};
OtmfGameInfo g_game = {};

// ---- the map
OtmfMapInfo g_map = {};
bool g_inMap = false;
std::string g_mapUid, g_mapMood, g_mapComments;
void setMap(const char* uid, const char* mood, const char* comments = "") {
    g_mapUid = uid;
    g_mapMood = mood;
    g_mapComments = comments;
    g_map = OtmfMapInfo{};
    g_map.size = sizeof(g_map);
    g_map.path = "";
    g_map.uid = g_mapUid.c_str();
    g_map.name = uid;
    g_map.author = "";
    g_map.environment = "Stadium";
    g_map.name_formatted = uid;
    g_map.mood = g_mapMood.c_str();
    g_map.map_type = "Race";
    g_map.comments = g_mapComments.c_str();
    g_inMap = true;
}

// ---- the shader section
struct Param {
    std::string type; // float, int, bool, enum, lut, color, vec4
    float v[4] = {};
};
std::map<std::string, Param> g_params;
std::map<std::string, bool> g_passes;
bool g_attached = false;    // the host attached the pack (NOT_SUPPORTED before)
std::string g_look = "vibrant", g_level = "medium";
bool g_auto = true;
std::vector<std::string> g_loadLookCalls, g_setLookCalls;
int g_paramCalls = 0;
std::map<std::string, int> g_wrongType;
const char* const kLevels[] = {"low", "medium", "high", "extreme"};

std::string readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

// Each top-level object of the array at "key" (plugin.json as make_manifest.py writes it), strings skipped.
std::vector<std::string> objects(const std::string& json, const char* key) {
    std::vector<std::string> out;
    size_t at = json.find(std::string("\"") + key + "\"");
    if (at == std::string::npos) return out;
    at = json.find('[', at);
    int depth = 0;
    size_t start = 0;
    for (size_t i = at + 1; i < json.size(); i++) {
        const char c = json[i];
        if (c == '"') {
            for (i++; i < json.size() && json[i] != '"'; i++) {
                if (json[i] == '\\') i++;
            }
            continue;
        }
        if (c == '{' || c == '[') {
            if (depth++ == 0) start = i;
        } else if (c == '}' || c == ']') {
            if (depth == 0) break;
            if (--depth == 0) out.push_back(json.substr(start, i - start + 1));
        }
    }
    return out;
}

std::string member(const std::string& obj, const char* key) {
    const size_t k = obj.find(std::string("\"") + key + "\"");
    if (k == std::string::npos) return std::string();
    const size_t q1 = obj.find('"', obj.find(':', k) + 1);
    return obj.substr(q1 + 1, obj.find('"', q1 + 1) - q1 - 1);
}

void loadParams() {
    const std::string json = readFile(std::string(TMVS_PACK) + "/plugin.json");
    for (const std::string& p : objects(json, "params")) g_params[member(p, "name")].type = member(p, "type");
    for (const std::string& p : objects(json, "passes")) {
        if (!member(p, "name").empty() && member(p, "host").empty()) g_passes[member(p, "name")] = true;
    }
}

bool applyLookFile(const std::string& path) {
    std::ifstream f(path);
    if (!f) return false;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t eq = line.find('=');
        if (line.empty() || line[0] == ';' || line[0] == '[' || eq == std::string::npos) continue;
        auto p = g_params.find(line.substr(0, eq));
        if (p == g_params.end()) continue;
        float v[4] = {0, 0, 0, 1};
        std::sscanf(line.c_str() + eq + 1, "%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3]);
        std::memcpy(p->second.v, v, sizeof(v));
    }
    return true;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// shader.rs: <user>/looks wins over <pack>/looks; <name>-<level>.ini, else <name>.ini.
std::string lookFile(const std::string& name, const std::string& level) {
    for (const std::string& dir : {g_data + "/looks", std::string(TMVS_PACK) + "/looks"}) {
        if (fs::exists(fs::u8path(dir + "/" + name + "-" + level + ".ini"))) return dir + "/" + name + "-" + level + ".ini";
        if (fs::exists(fs::u8path(dir + "/" + name + ".ini"))) return dir + "/" + name + ".ini";
    }
    return std::string();
}

std::string moodLook() {
    if (!g_inMap) return "vibrant";
    if (g_mapMood == "Night") return "night";
    if (g_mapMood == "Sunrise" || g_mapMood == "Sunset") return "golden-hour";
    return "vibrant";
}

OtmfResult setLook(OtmfPluginHandle, const char* look, const char* level) {
    if (!g_attached) return OTMF_ERR_NOT_SUPPORTED;
    g_setLookCalls.push_back(std::string(look ? look : "(null)") + "|" + (level ? level : "(null)"));
    std::string lv = g_level;
    if (level) {
        lv = lower(level);
        bool known = false;
        for (const char* l : kLevels) known = known || lv == l;
        if (!known) return OTMF_ERR_INVALID_ARG;
    }
    const bool autoLook = !look || !*look;
    std::string name = autoLook ? moodLook() : std::string(look);
    if (name.size() > 4 && name.compare(name.size() - 4, 4, ".ini") == 0) name.resize(name.size() - 4);
    const std::string file = lookFile(name, lv);
    if (file.empty()) return OTMF_ERR_INVALID_ARG;
    applyLookFile(file);
    g_look = name;
    g_level = lv;
    g_auto = autoLook;
    g_settings["shader.look"] = autoLook ? "" : name;
    g_settings["shader.level"] = lv;
    return OTMF_OK;
}

OtmfResult getLook(OtmfPluginHandle, char* look, size_t lookSize, char* level, size_t levelSize, int32_t* autoLook) {
    if (!g_attached) return OTMF_ERR_NOT_SUPPORTED;
    if (look && lookSize) std::snprintf(look, lookSize, "%s", g_look.c_str());
    if (level && levelSize) std::snprintf(level, levelSize, "%s", g_level.c_str());
    if (autoLook) *autoLook = g_auto ? 1 : 0;
    return OTMF_OK;
}

OtmfResult loadLook(OtmfPluginHandle, const char* file) {
    if (!g_attached) return OTMF_ERR_NOT_SUPPORTED;
    g_loadLookCalls.push_back(file);
    std::string name = file;
    for (const std::string& dir : {g_data + "/looks", std::string(TMVS_PACK) + "/looks"}) {
        if (applyLookFile(dir + "/" + name + ".ini")) return OTMF_OK;
    }
    return OTMF_ERR_INVALID_ARG;
}

OtmfResult setParam(const char* name, const char* const* types, int typeCount, const float* v, int n) {
    if (!g_attached) return OTMF_ERR_NOT_SUPPORTED;
    g_paramCalls++;
    auto p = g_params.find(name);
    if (p == g_params.end()) {
        g_wrongType[std::string("unknown ") + name]++;
        return OTMF_ERR_INVALID_ARG;
    }
    bool ok = false;
    for (int i = 0; i < typeCount; i++) ok = ok || p->second.type == types[i];
    if (!ok) {
        g_wrongType[name]++;
        return OTMF_ERR_INVALID_ARG;
    }
    for (int i = 0; i < n; i++) p->second.v[i] = v[i];
    return OTMF_OK;
}
OtmfResult setFloat(OtmfPluginHandle, const char* name, float v) {
    static const char* const t[] = {"float"};
    return setParam(name, t, 1, &v, 1);
}
OtmfResult setInt(OtmfPluginHandle, const char* name, int32_t v) {
    static const char* const t[] = {"int", "bool", "enum", "lut"};
    const float f = static_cast<float>(v);
    return setParam(name, t, 4, &f, 1);
}
OtmfResult setVec4(OtmfPluginHandle, const char* name, const float v[4]) {
    static const char* const t[] = {"color", "vec4"};
    return setParam(name, t, 2, v, 4);
}
OtmfResult getFloat(OtmfPluginHandle, const char* name, float* out) {
    auto p = g_params.find(name);
    if (!g_attached) return OTMF_ERR_NOT_SUPPORTED;
    if (p == g_params.end()) return OTMF_ERR_INVALID_ARG;
    *out = p->second.v[0];
    return OTMF_OK;
}
OtmfResult getInt(OtmfPluginHandle, const char* name, int32_t* out) {
    auto p = g_params.find(name);
    if (!g_attached) return OTMF_ERR_NOT_SUPPORTED;
    if (p == g_params.end()) return OTMF_ERR_INVALID_ARG;
    *out = static_cast<int32_t>(p->second.v[0]);
    return OTMF_OK;
}
OtmfResult getVec4(OtmfPluginHandle, const char* name, float out[4]) {
    auto p = g_params.find(name);
    if (!g_attached) return OTMF_ERR_NOT_SUPPORTED;
    if (p == g_params.end()) return OTMF_ERR_INVALID_ARG;
    std::memcpy(out, p->second.v, sizeof(p->second.v));
    return OTMF_OK;
}
OtmfResult setEnabled(OtmfPluginHandle, const char* pass, int32_t on) {
    if (!g_attached) return OTMF_ERR_NOT_SUPPORTED;
    auto p = g_passes.find(pass);
    if (p == g_passes.end()) return OTMF_ERR_INVALID_ARG;
    p->second = on != 0;
    return OTMF_OK;
}

// ---- the rest of the host
void hostLog(OtmfPluginHandle, int32_t level, const char* text) {
    g_log.push_back(std::to_string(level) + " " + text);
    std::printf("     log %d: %s\n", level, text);
}
int32_t getString(OtmfPluginHandle, const char* key, const char* fb, char* out, uint32_t size) {
    auto it = g_settings.find(key);
    const std::string v = it == g_settings.end() ? std::string(fb ? fb : "") : it->second;
    if (out && size) std::snprintf(out, size, "%s", v.c_str());
    return static_cast<int32_t>(v.size());
}
void setString(OtmfPluginHandle, const char* k, const char* v) { g_settings[k] = v ? v : ""; }
int32_t getIntS(OtmfPluginHandle, const char* k, int32_t fb) {
    auto it = g_settings.find(k);
    return it == g_settings.end() ? fb : std::atoi(it->second.c_str());
}
void setIntS(OtmfPluginHandle, const char* k, int32_t v) { g_settings[k] = std::to_string(v); }
float getFloatS(OtmfPluginHandle, const char* k, float fb) {
    auto it = g_settings.find(k);
    return it == g_settings.end() ? fb : static_cast<float>(std::atof(it->second.c_str()));
}
void setFloatS(OtmfPluginHandle, const char* k, float v) { g_settings[k] = std::to_string(v); }
const char* dataFolder(OtmfPluginHandle) { return g_data.c_str(); }
void* imguiContext() { return ImGui::GetCurrentContext(); }
int32_t imguiVersion() { return IMGUI_VERSION_NUM; }
void* allocFn(size_t n, void*) { return std::malloc(n); }
void freeFn(void* p, void*) { std::free(p); }
void imguiAllocators(void** a, void** f, void** u) {
    *a = reinterpret_cast<void*>(&allocFn);
    *f = reinterpret_cast<void*>(&freeFn);
    *u = nullptr;
}
uint32_t imguiLayout(uint32_t* out, uint32_t count) {
    uint32_t mine[OTMF_IMGUI_LAYOUT_COUNT];
    otmf_imgui_layout_mine(mine);
    for (uint32_t i = 0; i < count && i < OTMF_IMGUI_LAYOUT_COUNT; i++) out[i] = mine[i];
    return OTMF_IMGUI_LAYOUT_COUNT;
}
const OtmfStyle* style() { return &g_style; }
const OtmfUiMetrics* uiMetrics() { return &g_metrics; }
const OtmfGameInfo* gameInfo() { return &g_game; }
int32_t g_gameState = OTMF_STATE_SOLO_RACE;
uint32_t g_hostFlags = 0;   // OpenTMF's own and the other plugins'
uint32_t g_pluginFlags = 0; // ours, kept while we are off (otmf_host.cpp Owner::hostFlags)
double g_t = 100.0; // the plugin's clock (s)
double g_frameSeconds = 1.0 / 60.0;
uint32_t g_frameFlags = 0;
int32_t gameState() { return g_gameState; }
int32_t isOnline() { return 0; }
int32_t actionsAllowed(OtmfPluginHandle) { return 1; }
const OtmfMapInfo* currentMap(OtmfPluginHandle) { return g_inMap ? &g_map : nullptr; }
void subscribe(OtmfPluginHandle, uint32_t mask) { g_subscribed = mask; }
int32_t registerHotkey(OtmfPluginHandle, const char* action, const char*, const char* key, OtmfCallback cb, void* user) {
    g_hotkeys.push_back({action ? action : "", key ? key : "", cb, user});
    return static_cast<int32_t>(g_hotkeys.size() - 1);
}
const char* hotkeyText(OtmfPluginHandle, int32_t handle) {
    return handle >= 0 && handle < static_cast<int32_t>(g_hotkeys.size()) ? g_hotkeys[handle].key.c_str() : "";
}
int32_t g_hostMenu = 0; // OpenTMF's own menu is open
int32_t menuOpen() { return g_hostMenu; }
uint64_t createTexture(OtmfPluginHandle, uint32_t w, uint32_t h, const void* rgba) {
    if (!w || !h || !rgba) return 0;
    if (g_keepPixels) {
        const unsigned char* p = static_cast<const unsigned char*>(rgba);
        shots::textures()[static_cast<uint64_t>(g_textures + 1)] = {static_cast<int>(w), static_cast<int>(h), std::vector<unsigned char>(p, p + static_cast<size_t>(w) * h * 4)};
    }
    return static_cast<uint64_t>(++g_textures);
}
void releaseTexture(OtmfPluginHandle, uint64_t) {}
OtmfResult registerPanel(OtmfPluginHandle, const OtmfPanelDef* def) {
    if (g_noPanels) return OTMF_ERR_NOT_SUPPORTED;
    g_panels.push_back(*def);
    return OTMF_OK;
}
void unregisterPanel(OtmfPluginHandle, const char* key) {
    for (size_t i = g_panels.size(); i-- > 0;) {
        if (key && !std::strcmp(g_panels[i].key, key)) g_panels.erase(g_panels.begin() + static_cast<std::ptrdiff_t>(i));
    }
}
OtmfResult openPage(OtmfPluginHandle, const char* key) {
    g_opened.push_back(key ? key : "");
    return OTMF_OK;
}
void notify(OtmfPluginHandle, const OtmfToast*) {}
uint32_t hostFlags() { return g_hostFlags | g_pluginFlags; }
void setHostFlag(OtmfPluginHandle, uint32_t flag, int32_t on) {
    flag &= OTMF_HOST_FLAG_CAPTURE | OTMF_HOST_FLAG_PHOTO;
    g_pluginFlags = on ? g_pluginFlags | flag : g_pluginFlags & ~flag;
}
// otmf_host.cpp otmf_ui_frame_end: no widgets with a flag on, but always with OpenTMF's menu open.
bool widgetsLeave() { return !g_hostMenu && (hostFlags() & (OTMF_HOST_FLAG_CAPTURE | OTMF_HOST_FLAG_PHOTO)) != 0; }
int32_t currentView() { return 0; }
const OtmfVideoFrame* videoFrame() { return nullptr; }
void disableSelf(OtmfPluginHandle, const char* reason) {
    check(false, std::string("disable_self: ") + (reason ? reason : ""));
}

OtmfHostApi makeHost(bool abi11) {
    OtmfHostApi a = {};
    a.size = abi11 ? sizeof(a) : static_cast<uint32_t>(offsetof(OtmfHostApi, shader_set_look));
    a.abi = OTMF_ABI;
    a.abi_minor = abi11 ? OTMF_ABI_MINOR : 0;
    a.plugin = kHandle;
    a.log = &hostLog;
    a.get_string = &getString;
    a.set_string = &setString;
    a.get_int = &getIntS;
    a.set_int = &setIntS;
    a.get_float = &getFloatS;
    a.set_float = &setFloatS;
    a.data_folder = &dataFolder;
    a.imgui_context = &imguiContext;
    a.imgui_version = &imguiVersion;
    a.imgui_allocators = &imguiAllocators;
    a.imgui_layout = &imguiLayout;
    a.style = &style;
    a.ui_metrics = &uiMetrics;
    a.game_info = &gameInfo;
    a.get_game_state = &gameState;
    a.is_online = &isOnline;
    a.actions_allowed = &actionsAllowed;
    a.current_map = &currentMap;
    a.subscribe = &subscribe;
    a.register_hotkey = &registerHotkey;
    a.hotkey_text = &hotkeyText;
    a.menu_open = &menuOpen;
    a.create_texture_rgba = &createTexture;
    a.release_texture = &releaseTexture;
    a.register_panel = &registerPanel;
    a.unregister_panel = &unregisterPanel;
    a.open_page = &openPage;
    a.notify = &notify;
    a.set_host_flag = &setHostFlag;
    a.host_flags = &hostFlags;
    a.current_view = &currentView;
    a.video_frame = &videoFrame;
    a.disable_self = &disableSelf;
    a.shader_set_float = &setFloat;
    a.shader_set_int = &setInt;
    a.shader_set_vec4 = &setVec4;
    a.shader_get_float = &getFloat;
    a.shader_get_int = &getInt;
    a.shader_get_vec4 = &getVec4;
    a.shader_set_enabled = &setEnabled;
    a.shader_load_look = &loadLook;
    if (abi11) {
        a.shader_set_look = &setLook;
        a.shader_get_look = &getLook;
    }
    return a;
}

int g_escape = 0; // 2: press Esc in the next frame, 1: release it

// capture_keyboard (OpenTMF 80c6be0, ABI 1.1).
int g_keyboardHeld = 0;
int g_keyboardCalls = 0;
OtmfResult captureKeyboard(OtmfPluginHandle, int32_t on) {
    g_keyboardHeld = on ? 1 : 0;
    g_keyboardCalls++;
    return OTMF_OK;
}
// capture_view, gpu_times, set_map_comments (OpenTMF ca9ba34, ABI 1.1).
OtmfResult g_viewResult = OTMF_OK;
int g_viewCalls = 0;
uint32_t g_viewW = 0, g_viewH = 0;
OtmfViewImageCallback g_viewCb = nullptr;
OtmfResult captureView(OtmfPluginHandle, uint32_t w, uint32_t h, OtmfViewImageCallback cb, void*) {
    g_viewCalls++;
    if (g_viewResult == OTMF_OK) g_viewW = w, g_viewH = h, g_viewCb = cb;
    return g_viewResult;
}
// The answer frames later: green, with padded rows.
void answerView(OtmfResult result) {
    if (!g_viewCb) return;
    const uint32_t row = g_viewW * 4 + 64;
    std::vector<unsigned char> px(static_cast<size_t>(row) * g_viewH, 0);
    for (uint32_t y = 0; y < g_viewH; y++) {
        for (uint32_t x = 0; x < g_viewW; x++) px[static_cast<size_t>(y) * row + x * 4 + 1] = px[static_cast<size_t>(y) * row + x * 4 + 3] = 255;
    }
    OtmfViewImage image = {sizeof(image), result, g_viewW, g_viewH, row, result == OTMF_OK ? px.data() : nullptr};
    const OtmfViewImageCallback cb = g_viewCb;
    g_viewCb = nullptr;
    cb(nullptr, &image);
}
int g_timesCalls = 0;
const OtmfGpuPassTime kTimes[] = {{"scene/opaque", 3.0f}, {"tmvs/LinearDepth", 0.29f}, {"tmvs/OcclusionShadow", 0.42f}, {"tmvs/BilateralBlur", 0.2f},
                                             {"tmvs/HeightSplat", 0.81f}, {"tmvs/sky-env", 0.1f}, {"pack/tmvs-look/bloom-down-1", 0.2f},
                                             {"pack/tmvs-look/bloom-up-1", 0.13f}, {"pack/tmvs-look/final", 0.18f}, {"host/depth copy", 0.05f}};
const OtmfGpuPassTime* g_times = kTimes;
uint32_t g_timesCount = 10;
OtmfResult g_timesResult = OTMF_OK;
OtmfResult gpuTimes(OtmfPluginHandle, OtmfGpuTimes* out) {
    g_timesCalls++;
    if (g_timesResult != OTMF_OK) return g_timesResult;
    out->count = g_timesCount;
    out->passes = g_timesCount ? g_times : nullptr;
    out->total_ms = 0.0f;
    for (uint32_t i = 0; i < g_timesCount; i++) out->total_ms += g_times[i].ms;
    return OTMF_OK;
}
OtmfResult setMapComments(OtmfPluginHandle, const char* comments) {
    if (g_gameState != OTMF_STATE_EDITOR || !g_inMap) return OTMF_ERR_WRONG_STATE;
    g_mapComments = comments;
    g_map.comments = g_mapComments.c_str();
    return OTMF_OK;
}
// shader_host_key_known, get_mod_packs (OpenTMF 0a79c9a, ABI 1.1): the keys OpenTMF lacks there.
std::vector<std::string> g_unknownKeys = {"NeonTrail",       "TrailColor",    "TrailWidth", "TrailTyres",  "TrailDuration", "TrailKeepRuns",
                                          "CasterAlphaTest", "GameSkyClouds", "OverlapFix", "MSAASamples", "RenderScale",   "FsrSharpness", "GameNight", "EngineMoon", "EvenBlockLight", "RealisticClouds",
                                          "VideoCodec",      "VideoQuality",  "Video10Bit", "VideoBitrate", "VideoEncoder", "VideoFfmpegPreset",
                                          "VideoOwnFrames",  "VideoShutter",  "VideoAspect",   "VideoExportBest"};
int g_knownCalls = 0;
int32_t hostKeyKnown(OtmfPluginHandle, const char* key) {
    g_knownCalls++;
    if (std::strncmp(key, "tmvs.", 5)) return 0;
    return std::find(g_unknownKeys.begin(), g_unknownKeys.end(), key + 5) == g_unknownKeys.end();
}
std::vector<std::array<std::string, 3>> g_modFiles;
int g_modCalls = 0;
int32_t getModPacks(OtmfPluginHandle, OtmfModPack* out, int32_t capacity) {
    static std::vector<std::array<std::string, 3>> kept; // the last answer's strings go with the next call
    for (auto& k : kept) k.fill("gone");
    kept = g_modFiles;
    g_modCalls++;
    for (int32_t i = 0; i < capacity && i < static_cast<int32_t>(kept.size()); i++) out[i] = {kept[i][0].c_str(), kept[i][1].c_str(), kept[i][2].c_str()};
    return static_cast<int32_t>(kept.size());
}
#include "clips_part.h"

// The table ends before photo_get_state (OpenTMF 0a79c9a); capture false: already before capture_keyboard.
OtmfHostApi makeHostKeys(bool capture) {
    OtmfHostApi a = makeHost(true);
    a.size = static_cast<uint32_t>(capture ? offsetof(OtmfHostApi, photo_get_state) : offsetof(OtmfHostApi, capture_keyboard));
    a.capture_keyboard = &captureKeyboard;
    a.capture_view = &captureView;
    a.gpu_times = &gpuTimes;
    a.set_map_comments = &setMapComments;
    a.shader_host_key_known = &hostKeyKnown;
    a.get_mod_packs = &getModPacks;
    addClips(a);
    return a;
}

void photoPublish(); // photo_part.h
void photoRender();

// One frame as OpenTMF draws it: the plugin's menu pages (each MENU_PAGE panel in the page window), then draw_overlay.
void frame(const OtmfPluginCallbacks& cb, int count = 1) {
    for (int n = 0; n < count; n++) {
        setTestClock(g_t += g_frameSeconds);
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(1920, 1080);
        io.DeltaTime = 1.0f / 60.0f;
        if (g_escape > 0) {
            io.AddKeyEvent(ImGuiKey_Escape, g_escape == 2);
            g_escape = g_escape == 2 ? 1 : 0;
        }
        photoPublish();
        ImGui::NewFrame();
        for (const OtmfPanelDef& p : g_panels) {
            if (p.flags & OTMF_PANEL_HUD) continue;
            ImGui::SetNextWindowSize(ImVec2(1000, 700));
            ImGui::Begin(p.key);
            p.draw(p.user);
            ImGui::End();
        }
        if (cb.draw_overlay) cb.draw_overlay();
        // The widgets come after the overlays (tmf-plugins lib.rs frame, otmf_ui_frame_end).
        const std::vector<OtmfPanelDef> widgets = g_panels;
        for (const OtmfPanelDef& p : widgets) {
            if (!(p.flags & OTMF_PANEL_HUD) || !g_widgetHidden || !g_widgetTab) continue;
            ImGui::SetNextWindowSize(ImVec2(1000, 700));
            ImGui::Begin("menu or free window");
            if (g_widgetTab == 1) ImGui::BeginChild("##plugin_page");
            if (ImGui::BeginTabBar("##panels")) {
                if (ImGui::BeginTabItem(p.title)) {
                    p.draw(p.user);
                    g_widgetTabText = ImGui::GetItemRectSize();
                    ImGui::EndTabItem();
                }
                ImGui::EndTabBar();
            }
            if (g_widgetTab == 1) ImGui::EndChild();
            ImGui::End();
        }
        for (const OtmfPanelDef& p : widgets) {
            if (!(p.flags & OTMF_PANEL_HUD) || g_widgetHidden || widgetsLeave()) continue;
            ImGui::SetNextWindowPos(g_widget);
            ImGui::Begin(p.key, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoInputs);
            const float scale = g_style.scale;
            g_style.scale = scale * g_widgetScale;
            ImGui::SetWindowFontScale(g_widgetScale);
            p.draw(p.user);
            g_style.scale = scale;
            ImGui::SetWindowFontScale(1.0f);
            g_widgetSize = ImGui::GetWindowSize();
            ImGui::End();
        }
        ImGui::Render();
        photoRender();
        OtmfFrameInfo info = {};
        info.size = sizeof(info);
        info.flags = g_frameFlags;
        info.gpu_frame_ms = -1.0;
        if (cb.on_frame) cb.on_frame(&info);
    }
}

void event(const OtmfPluginCallbacks& cb, uint32_t type, int32_t timeMs = -1) {
    // shader.rs set_mood: at a map load the host applies the mood's look to packs in auto mode, before the plugins hear of it.
    if (type == OTMF_EVENT_MAP_LOADED && g_attached && g_auto) {
        const std::string file = lookFile(moodLook(), g_level);
        if (!file.empty()) {
            applyLookFile(file);
            g_look = moodLook();
        }
    }
    OtmfEvent e = {};
    e.size = sizeof(e);
    e.type = type;
    e.time_ms = timeMs;
    e.map = g_inMap && type == OTMF_EVENT_MAP_LOADED ? &g_map : nullptr;
    e.path = "";
    e.source = "";
    if (cb.on_event) cb.on_event(&e);
}

std::string stateField(const char* key) {
    const std::string s = tmvs_test_state();
    const std::string k = std::string(key) + "=";
    size_t at = s.find(k);
    if (at == std::string::npos) return "?";
    at += k.size();
    return s.substr(at, s.find(';', at) - at);
}

float expected(const char* preset, int level, FieldId f) { return kPresetValues[builtInIndex(preset)][level][f][0]; }
bool near(float a, float b) { return std::fabs(a - b) < 1e-3f; }

bool drawn(const char* window) {
    const ImGuiWindow* w = ImGui::FindWindowByName(window);
    return w && w->Active;
}

// The alpha of the last dark rectangle from the menu window's top left corner (ui::glass).
int groundAlpha() {
    const ImGuiWindow* w = ImGui::FindWindowByName("TM Vibrant Shaders");
    int alpha = -1;
    if (!w) return alpha;
    for (const ImDrawVert& v : w->DrawList->VtxBuffer) {
        if (near(v.pos.x, w->Pos.x) && near(v.pos.y, w->Pos.y) && ((v.col >> IM_COL32_R_SHIFT) & 255u) == 6u) alpha = static_cast<int>(v.col >> IM_COL32_A_SHIFT);
    }
    return alpha;
}

// One frame with TMVS' slider and cycler alone in a window, for keys and the mouse on them.
struct Widgets {
    float value = 0.25f;
    int choice = 0;
    ImVec2 slider, sliderMax, cycler, cyclerMax;
    bool focused = false;
};
void widgetFrame(Widgets& w) {
    ImGuiIO& io = ImGui::GetIO();
    io.DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(100, 100));
    ImGui::SetNextWindowSize(ImVec2(500, 200));
    ImGui::Begin("widgets");
    {
        const ui::Frame style(reinterpret_cast<const HorizonHostApi*>(0), true);
        static const char* const kItems[] = {"A", "B", "C"};
        w.slider = ImGui::GetCursorScreenPos();
        ui::themeSlider("##slider", &w.value, false, 0.0f, 1.0f, "%.2f", 300.0f);
        w.sliderMax = ImGui::GetItemRectMax();
        w.cycler = ImGui::GetCursorScreenPos();
        ui::cycler("##cycler", &w.choice, kItems, 3, ImVec2(200, 24));
        w.focused = ImGui::IsItemFocused();
        w.cyclerMax = ImGui::GetItemRectMax();
    }
    ImGui::End();
    ImGui::Render();
}
void tap(Widgets& w, ImGuiKey key) {
    ImGui::GetIO().AddKeyEvent(key, true);
    widgetFrame(w);
    ImGui::GetIO().AddKeyEvent(key, false);
    widgetFrame(w);
}
void click(Widgets& w, ImVec2 at) {
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(at.x, at.y);
    widgetFrame(w);
    io.AddMouseButtonEvent(0, true);
    widgetFrame(w);
    io.AddMouseButtonEvent(0, false);
    widgetFrame(w);
}

// The keys OpenTMF 80c6be0 gives ImGui (arrows, Ctrl, the period) on the menu's own widgets.
void checkKeys() {
    Widgets w;
    widgetFrame(w);
    widgetFrame(w);
    ImGuiIO& io = ImGui::GetIO();
    // Ctrl+click on a slider: type the value
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_LeftCtrl, true);
    click(w, ImVec2(w.slider.x + 60, (w.slider.y + w.sliderMax.y) * 0.5f));
    io.AddKeyEvent(ImGuiKey_LeftCtrl, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    widgetFrame(w);
    check(io.WantTextInput && near(w.value, 0.25f), "Ctrl+click on a slider opens its text field, the value stays");
    for (char c : std::string("0.75")) io.AddInputCharacter(static_cast<unsigned>(c));
    widgetFrame(w);
    widgetFrame(w);
    tap(w, ImGuiKey_Enter);
    check(near(w.value, 0.75f), "typed 0.75, Enter: the slider is at 0.75 (" + std::to_string(w.value) + ")");
    widgetFrame(w);
    check(!io.WantTextInput, "the text field is closed again");
    // a click on the value goes on, the arrow keys follow while it has the focus
    click(w, ImVec2((w.cycler.x + w.cyclerMax.x) * 0.5f, (w.cycler.y + w.cyclerMax.y) * 0.5f));
    check(w.choice == 1, "a click on a choice goes to the next one");
    check(w.focused, "... and gives it the focus");
    tap(w, ImGuiKey_RightArrow);
    check(w.choice == 2, "right arrow: the next choice");
    tap(w, ImGuiKey_LeftArrow);
    tap(w, ImGuiKey_LeftArrow);
    check(w.choice == 0, "left arrow twice: two back");
    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    widgetFrame(w);
}

decltype(&otmf_plugin_init) g_init = &otmf_plugin_init; // --exit: the one of the library itself
OtmfPluginCallbacks start(OtmfHostApi& host) {
    g_panels.clear();
    g_hotkeys.clear();
    OtmfPluginCallbacks cb = {};
    cb.size = sizeof(cb);
    check(g_init(&host, &cb) == 0, "otmf_plugin_init returns 0");
    return cb;
}

#include "race_part.h"
#include "photo_part.h"
#include "widgets_part.h"
#include "video_part.h"
#include "lock_part.h"
#include "together_part.h"
#include "review_part.h"

// ---- --shots <out> <repo>: every page in every theme as a picture (shots.h), with the fonts and colours TMVS has
// (menu.cpp ownTheme, loadFonts). OpenTMF's own are close to them.
struct ShotTheme {
    const char* name;
    uint32_t theme;
    ImFont *body, *label, *small, *title, *display;
};
std::vector<ShotTheme> g_shotThemes;

void loadShotFonts(const std::string& repo) {
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    auto font = [&](const std::string& path, float px) { return fs::exists(fs::u8path(path)) ? atlas->AddFontFromFileTTF(path.c_str(), px) : atlas->AddFontDefault(); };
    const std::string own = repo + "/third_party/fonts/", system = "C:/Windows/Fonts/";
    g_shotThemes.push_back({"stadium", OTMF_THEME_STADIUM, font(own + "Barlow-Regular.ttf", 16.0f), font(own + "BarlowCondensed-Bold.ttf", 17.0f),
                            font(own + "Barlow-Medium.ttf", 13.5f), font(own + "BarlowCondensed-ExtraBoldItalic.ttf", 30.0f),
                            font(own + "BarlowCondensed-ExtraBoldItalic.ttf", 44.0f)});
    g_shotThemes.push_back({"exchange", OTMF_THEME_EXCHANGE, font(system + "segoeui.ttf", 16.0f), font(system + "seguisb.ttf", 15.0f),
                            font(system + "segoeui.ttf", 13.0f), font(system + "segoeuib.ttf", 26.0f), font(system + "segoeuib.ttf", 30.0f)});
    ImFont* body = font(system + "segoeui.ttf", 17.0f);
    ImFont* title = font(system + "seguisb.ttf", 22.0f);
    g_shotThemes.push_back({"classic", OTMF_THEME_CLASSIC, body, body, body, title, title});
}

OtmfColor hex(unsigned v, float a = 1.0f) {
    return {static_cast<float>((v >> 16) & 255u) / 255.0f, static_cast<float>((v >> 8) & 255u) / 255.0f, static_cast<float>(v & 255u) / 255.0f, a};
}

void useShotTheme(const ShotTheme& t) {
    ImGui::GetIO().FontDefault = t.body;
    OtmfStyle& s = g_style;
    s.theme = t.theme;
    s.font_body = t.body;
    s.font_label = s.font_bold = t.label;
    s.font_small = t.small;
    s.font_title = t.title;
    s.font_display = t.display;
    const bool ex = t.theme == OTMF_THEME_EXCHANGE;
    s.accent = hex(ex ? 0xd92828u : 0x40e894u);
    s.accent2 = ex ? hex(0xe04f4fu) : hex(0x74f0b2u);
    s.accent_deep = hex(ex ? 0xaa1c1cu : 0x40e894u);
    s.accent_ink = hex(ex ? 0xffffffu : 0x06120du);
    s.text = hex(ex ? 0xeeeeeeu : 0xeef6f2u);
    s.text2 = hex(ex ? 0xddddddu : 0xcfdcd6u);
    s.muted = hex(ex ? 0xa8aaaeu : 0xa9bdb5u);
    s.line = {1.0f, 1.0f, 1.0f, 0.08f};
    s.surface = hex(ex ? 0x3e3e3eu : 0x151d20u);
    s.surface3 = hex(ex ? 0x525252u : 0x222c2fu);
    s.field = ex ? hex(0x2a2a2au) : OtmfColor{1.0f, 1.0f, 1.0f, 0.07f};
    s.field_border = ex ? hex(0x585858u) : OtmfColor{1.0f, 1.0f, 1.0f, 0.0f};
    s.button = ex ? hex(0x4a4a4au) : OtmfColor{1.0f, 1.0f, 1.0f, 0.10f};
    s.button_hover = ex ? hex(0x555555u) : OtmfColor{1.0f, 1.0f, 1.0f, 0.16f};
    s.radius_sm = ex ? 6.0f : 0.0f;
    s.radius = ex ? 10.0f : 0.0f;
    s.radius_pill = ex ? 15.0f : 0.0f;
    s.menu_tint = ex ? OtmfColor{20 / 255.0f, 20 / 255.0f, 20 / 255.0f, 0.60f} : OtmfColor{6 / 255.0f, 12 / 255.0f, 16 / 255.0f, 0.62f};
}

int takeShots(const OtmfPluginCallbacks& cb, const std::string& out, const std::string& repo) {
    fs::create_directories(fs::u8path(out));
    ImGuiIO& io = ImGui::GetIO();
    shots::Image back, blur;
    thumbs::decodeFile(repo + "/docs/images/realistic-start.jpg", 1920, back.rgba, back.w, back.h);
    thumbs::decodeFile(repo + "/docs/images/realistic-start.jpg", 120, blur.rgba, blur.w, blur.h);
    constexpr uint64_t kBack = 900001, kBlur = 900002;
    shots::textures()[kBack] = back;
    shots::textures()[kBlur] = blur;
    struct Page {
        int id;
        const char* name;
    };
    const Page pages[] = {{0, "shaders"}, {1, "customize"}, {2, "studio"}, {3, "maps"}, {4, "performance"}, {7, "video"},
                          {8, "packs"}, {10, "clips"}, {5, "settings"}, {6, "about"}, {9, "misc"}};
    int written = 0;
    for (const ShotTheme& theme : g_shotThemes) {
        for (int full = 0; full < 2; full++) {
            useShotTheme(theme);
            tmvs_test_full(full);
            int n = 0;
            for (const Page& page : pages) {
                tmvs_test_page(page.id);
                g_style.menu_blur = back.w ? kBlur : 0;
                auto next = [&] {
                    io.DisplaySize = ImVec2(1920, 1080);
                    io.DeltaTime = 0.1f;
                    ImGui::NewFrame();
                    if (back.w) ImGui::GetBackgroundDrawList()->AddImage(static_cast<ImTextureID>(kBack), ImVec2(0, 0), io.DisplaySize);
                    cb.draw_overlay();
                    ImGui::Render();
                };
                for (int i = 0; i < 8; i++) next();
                ImGuiWindow* child = nullptr;
                for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {
                    if (!w->Active || !std::strstr(w->Name, "TM Vibrant Shaders/page_")) continue;
                    if (!child || std::strstr(w->Name, "tmvsRows")) child = w;
                }
                const float max = child ? child->ScrollMax.y : 0.0f, step = child ? std::max(100.0f, child->InnerRect.GetHeight() - 60.0f) : 1.0f;
                int part = 0;
                for (float y = 0.0f;; y += step, part++) {
                    if (child) ImGui::SetScrollY(child, std::min(y, max));
                    next();
                    next();
                    shots::Image picture;
                    picture.w = 1920;
                    picture.h = 1080;
                    picture.rgba.assign(1920u * 1080u * 4u, 40);
                    shots::draw(picture, ImGui::GetDrawData());
                    char name[96];
                    std::snprintf(name, sizeof(name), "/%s%s_%02d_%s%s%s.png", theme.name, full ? "-full" : "", n, page.name, part ? "_" : "", part ? std::to_string(part).c_str() : "");
                    written += shots::writePng(out + name, picture) ? 1 : 0;
                    if (!child || y >= max || part >= 5) break;
                }
                n++;
            }
        }
        // photo mode with the compare split, the menu closed: its panel and the bar
        g_hotkeys[1].cb(g_hotkeys[1].user);
        photoFlag(OTMF_PHOTO_ACTIVE | OTMF_PHOTO_SPLIT, true);
        photo::setOther("Neon");
        for (int i = 0; i < 5; i++) {
            frame(cb); // the state from OpenTMF
            ImGui::NewFrame();
            if (back.w) ImGui::GetBackgroundDrawList()->AddImage(static_cast<ImTextureID>(kBack), ImVec2(0, 0), io.DisplaySize);
            cb.draw_overlay();
            ImGui::Render();
        }
        shots::Image picture;
        picture.w = 1920;
        picture.h = 1080;
        picture.rgba.assign(1920u * 1080u * 4u, 40);
        shots::draw(picture, ImGui::GetDrawData());
        written += shots::writePng(out + "/" + theme.name + "_photo.png", picture) ? 1 : 0;
        photoFlag(OTMF_PHOTO_ACTIVE | OTMF_PHOTO_SPLIT, false);
        frame(cb);
        g_hotkeys[1].cb(g_hotkeys[1].user);
    }
    std::printf("%d pictures in %s\n", written, out.c_str());
    return written ? 0 : 1;
}

} // namespace

static void hostListTests() {
    std::printf("--- host keys and resource packs from OpenTMF\n");
    const auto works = [](const char* key) {
        for (const FieldDef& f : kFields) {
            if (!std::strcmp(f.key, key)) return support(f) == Support::Works;
        }
        return false;
    };
    // the generated tables fit the pack
    const std::string manifest = readFile(std::string(TMVS_PACK) + "/plugin.json");
    for (const char* pass : kPasses) check(manifest.find("\"name\": \"" + std::string(pass) + "\"") != std::string::npos, std::string("pass ") + pass + " is in plugin.json");
    int bound = 0;
    for (const FieldDef& f : kFields) {
        const bool inManifest = manifest.find("\"host\": \"tmvs." + std::string(f.key) + "\"") != std::string::npos;
        if (inManifest != f.hostKey) check(false, std::string(f.key) + ": host key as in plugin.json");
        bound += f.hostKey ? 1 : 0;
    }
    check(bound > 90, std::to_string(bound) + " settings bound to host keys, as in plugin.json");

    const std::vector<std::string> today = g_unknownKeys;
    g_unknownKeys = {"NeonLight"};
    g_knownCalls = 0;
    const std::string zip = g_data + "/host list.zip";
    if (std::FILE* f = std::fopen(zip.c_str(), "wb")) {
        std::fputs("PK", f);
        std::fclose(f);
    }
    g_modFiles.clear();
    for (int i = 0; i < 70; i++) g_modFiles.push_back({"Stadium", "Pack " + std::to_string(i) + ".zip", zip});
    g_modFiles.push_back({"Speed", "Desert.ZIP", g_data + "/not there.zip"});
    OtmfHostApi host = makeHostKeys(true);
    OtmfPluginCallbacks cb = start(host);
    check(g_knownCalls == bound, "each host key asked once at the start (" + std::to_string(g_knownCalls) + ")");
    check(works("NeonTrail") && works("RenderScale") && works("GameSkyClouds"), "keys OpenTMF has: their rows are free");
    check(!works("NeonLight") && works("Contrast"), "a key it lacks: not; the pack's own settings always");
    if (!tmvs_test_window_open()) g_hotkeys[1].cb(g_hotkeys[1].user);
    tmvs_test_page(0);
    g_modCalls = 0;
    frame(cb, 5);
    check(g_modCalls == 0, "resource packs are not asked for on another page");
    tmvs_test_page(8);
    frame(cb, 30);
    check(g_modCalls == 2 && g_knownCalls == bound, "the page opens: the list once, again with room for all 71 (" + std::to_string(g_modCalls) + " calls), no key again");
    std::vector<packs::Pack> list;
    check(tmvs_test_packs(list) && list.size() == 71 && list[0].environment == "Stadium" && list[0].name == "Pack 0" && list[0].detail == "0.0 MB" &&
              list[70].environment == "Speed" && list[70].file == "Desert.ZIP" && list[70].name == "Desert" && list[70].detail.empty(),
          "all 71 with their own copies of the names");
    g_modFiles.resize(2);
    tmvs_test_page(0);
    frame(cb, 3);
    g_modCalls = 0;
    tmvs_test_page(8);
    frame(cb, 10);
    check(g_modCalls == 1, "opened again: asked again, once");
    tmvs_test_page(0);
    cb.shutdown();

    // ---- an OpenTMF whose table ends before the two
    OtmfHostApi without = makeHostKeys(true);
    without.size = static_cast<uint32_t>(offsetof(OtmfHostApi, shader_host_key_known));
    g_unknownKeys = today;
    g_knownCalls = g_modCalls = 0;
    cb = start(without);
    check(!works("NeonTrail") && !works("RenderScale") && works("NeonLight"), "without shader_host_key_known: the fixed list");
    if (!tmvs_test_window_open()) g_hotkeys[1].cb(g_hotkeys[1].user);
    tmvs_test_page(8);
    frame(cb, 3);
    list.clear();
    check(!tmvs_test_packs(list) && g_knownCalls == 0 && g_modCalls == 0, "without get_mod_packs: our own search, no call past the table");
    tmvs_test_page(0);
    cb.shutdown();
    // ---- both functions, with the keys OpenTMF 0a79c9a has: the same rows as the fixed list
    cb = start(host);
    check(!works("NeonTrail") && !works("RenderScale") && works("NeonLight"), "OpenTMF 0a79c9a: the same rows as the fixed list");
    cb.shutdown();
    // ---- OpenTMF 0.4.0: real night and the game's moon act there, last placed block on top does not
    g_unknownKeys = {"OverlapFix", "TrailKeepRuns", "EvenBlockLight", "RealisticClouds"};
    cb = start(host);
    check(works("GameNight") && works("EngineMoon") && works("CasterAlphaTest") && works("GameSkyClouds"), "OpenTMF 0.4.0: real night, moonlight, fence shadows, sunset clouds are free");
    for (const FieldDef& f : kFields) {
        if (!std::strcmp(f.key, "OverlapFix")) check(support(f) == Support::WaitsHost, "last placed block on top is not");
        if (!std::strcmp(f.key, "EvenBlockLight") || !std::strcmp(f.key, "RealisticClouds"))
            check(support(f) == Support::WaitsHost && isSystemField(f) && isMachineSetting(f) && f.kept && f.hostKey, std::string(f.key) + ": waits for OpenTMF, no part of a preset or a code");
        if (!std::strcmp(f.key, "EngineMoon")) check(f.tip && !std::strstr(f.tip, "next map"), "moonlight changes at once: nothing about the next map");
        if (!std::strcmp(f.key, "GameNight") || !std::strcmp(f.key, "EngineMoon")) check(isSystemField(f) && f.kept && f.hostKey, std::string(f.key) + ": no part of a preset or a code");
    }
    frame(cb, 3);
    check(g_params["GameNight"].v[0] == 1.0f && g_params["EngineMoon"].v[0] == 1.0f, "both reach OpenTMF at TMVS' default");
    tmvs_test_edit("GameNight", 0.0f);
    tmvs_test_edit("EngineMoon", 2.0f);
    tmvs_test_select("Horror");
    frame(cb, 3);
    check(g_params["GameNight"].v[0] == 0.0f && g_params["EngineMoon"].v[0] == 2.0f, "changed, and kept with another preset");
    tmvs_test_edit("GameNight", 1.0f);
    tmvs_test_edit("EngineMoon", 1.0f);
    frame(cb, 3);
    cb.shutdown();
    g_unknownKeys = today;
}

// --exit <library> [shutdown]: the plugin as OpenTMF loads it, with split times on and their threads used, and then the
// process ends, with or without shutdown. ctest looks at the exit code.
static int exitTest(const char* library, bool shutdown) {
#if defined(_WIN32)
    HMODULE lib = LoadLibraryW(fs::u8path(library).c_str());
    void* init = lib ? reinterpret_cast<void*>(GetProcAddress(lib, "otmf_plugin_init")) : nullptr;
#else
    void* lib = dlopen(library, RTLD_NOW | RTLD_LOCAL);
    void* init = lib ? dlsym(lib, "otmf_plugin_init") : nullptr;
#endif
    check(init != nullptr, std::string("loaded: ") + library);
    if (!init) return 1;
    g_init = reinterpret_cast<decltype(g_init)>(init);
    g_settings["Misc.Splits"] = "1";
    static OtmfHostApi host = makeHostKeys(true);
    addRace(host);
    OtmfPluginCallbacks cb = start(host);
    g_attached = true;
    loadMap(cb, "RaceMap");
    restart(cb);
    checkpoint(cb, 2000, 100.0f);
    frame(cb, 30);
    check(drawn("Split times##tmvs"), "split times drawn: their thread has been started");
    std::this_thread::sleep_for(std::chrono::milliseconds(300)); // it is done, but nobody joined it
    if (shutdown) cb.shutdown();
    std::printf("%s, the process ends %s shutdown\n", g_failures ? "FAILED" : "passed", shutdown ? "after" : "without");
    std::fflush(stdout);
    return g_failures ? 1 : 0;
}

int main(int argc, char** argv) {
    g_data = argc > 1 ? argv[1] : "host_test_data";
    std::error_code ec;
    fs::remove_all(g_data, ec);
    fs::create_directories(g_data, ec);
    loadParams();
    check(g_params.size() > 100 && g_params.count("Contrast") && g_params.count("Enabled") && g_params.count("Lut"), "plugin.json params read");
    check(!g_passes.empty(), "plugin.json passes read");

    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    const bool shotRun = argc > 4 && !std::strcmp(argv[2], "--shots");
    if (shotRun) loadShotFonts(argv[4]);
    unsigned char* px;
    int w, h;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    if (shotRun) {
        g_keepPixels = true;
        shots::textures()[900000] = {w, h, std::vector<unsigned char>(px, px + static_cast<size_t>(w) * static_cast<size_t>(h) * 4)};
        ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(900000));
    }
    g_style.size = sizeof(g_style);
    g_style.theme = OTMF_THEME_STADIUM;
    g_style.scale = 1.0f;
    g_metrics.size = sizeof(g_metrics);
    g_metrics.scale = 1.0f;
    g_game.size = sizeof(g_game);
    g_game.game = OTMF_GAME_OPENTMF;
    g_game.game_name = "OpenTMF";
    g_game.host_version = "0.4.0";
    g_game.platform = "test";
    g_game.language = "en";
    g_game.game_folder = "";
    static std::string userFolder;
    userFolder = g_data + "/user";
    fs::create_directories(fs::u8path(userFolder + "/Skins/Stadium/Mod"), ec);
    fs::create_directories(fs::u8path(userFolder + "/Skins/Island/Mod"), ec);
    fs::create_directories(fs::u8path(userFolder + "/Skins/Vehicles/CarCommon"), ec);
    for (const char* file : {"/Skins/Stadium/Mod/Stadium Clean.ZIP", "/Skins/Stadium/Mod/Stadium Clean.ZIP.loc", "/Skins/Stadium/Mod/Night Lights HD.zip",
                             "/Skins/Stadium/Mod/readme.txt", "/Skins/Island/Mod/Beach.zip"})
        std::fclose(std::fopen((userFolder + file).c_str(), "wb"));
    g_game.user_folder = userFolder.c_str();
    g_game.install_folder = "";

    if (argc > 3 && !std::strcmp(argv[2], "--exit")) return exitTest(argv[3], argc > 4);

    const OtmfPluginInfo* info = otmf_plugin_info();
    check(info && std::strcmp(info->id, "tmvs-look") == 0, "plugin info: tmvs-look");
    check(info && (info->caps & OTMF_CAP_SHADER) && (info->caps & OTMF_CAP_GAME_EVENTS) && (info->caps & OTMF_CAP_FRAME), "caps: shader, game events, frame");

    // ---- a new installation on a day map; the host attaches the pack a few frames after init
    // the preset pictures where the package has them: thumbnails/ next to the library (here the test program)
    const fs::path exeDir = fs::absolute(fs::u8path(argc > 0 ? argv[0] : "x")).parent_path();
    fs::create_directories(exeDir / "thumbnails", ec);
    for (const auto& e : fs::directory_iterator(fs::u8path(TMVS_TEST_THUMBS), ec)) {
        if (e.path().extension() == ".jpg") fs::copy_file(e.path(), exeDir / "thumbnails" / e.path().filename(), fs::copy_options::overwrite_existing, ec);
    }
    resetPhoto();
    for (int i = 5; shotRun && i < argc; i++) { // fake.clips=1|2 and fake.clipfolder=<folder>, see clips_part.h
        const std::string a = argv[i];
        if (a.rfind("fake.clips=", 0) == 0) g_clipsFake = std::atoi(a.c_str() + 11);
        if (a.rfind("fake.clipfolder=", 0) == 0) g_clipFolder = a.substr(16);
    }
    OtmfHostApi host = shotRun ? makeHostPhoto() : makeHostKeys(true);
    setMap("DayMap", "Day");
    OtmfPluginCallbacks cb = start(host);
    if (shotRun) {
        g_attached = true;
        frame(cb, 3);
        g_hotkeys[1].cb(g_hotkeys[1].user);
        for (int i = 5; i < argc; i++) { // Misc.Splits=1: a page with its parts open
            const std::string a = argv[i];
            const size_t eq = a.find('=');
            if (eq != std::string::npos && a.rfind("fake.", 0) != 0) tmvs_test_value(a.substr(0, eq).c_str(), static_cast<float>(std::atof(a.c_str() + eq + 1)));
        }
        return takeShots(cb, argv[3], argv[4]);
    }
    check(g_panels.size() == 1 && std::string(g_panels[0].key) == "look" && (g_panels[0].flags & OTMF_PANEL_MENU_PAGE), "one entry under Mods (the pages are in the window)");
    check(g_hotkeys.size() == 2 && g_hotkeys[0].key == "F7" && g_hotkeys[1].key == "F8", "hotkeys F7 (effects) and F8 (menu)");
    check(g_subscribed & (1u << OTMF_EVENT_MAP_LOADED), "subscribed to map loads");
    frame(cb, 3);
    check(g_paramCalls == 0, "no param set before the host attached the shader");
    g_attached = true;
    frame(cb, 2);
    check(stateField("preset") == "Vibrant" && stateField("intensity") == "medium" && stateField("auto") == "1", "new install: Vibrant, Medium, per map type");
    check(g_auto && g_look == "vibrant" && g_level == "medium", "host: auto look (vibrant), level medium");
    check(g_settings["shader.look"].empty() && g_settings["shader.level"] == "medium", "host saved auto + medium");
    check(near(g_params["Contrast"].v[0], expected("Vibrant", 1, F_Contrast)), "Contrast = Vibrant Medium");
    check(tmvs_test_pictures() == kPresetCount, "every built-in preset's picture loads from the package's thumbnails/ (" +
                                                    std::to_string(tmvs_test_pictures()) + " of " + std::to_string(kPresetCount) + ")");

    // ---- set the look
    tmvs_test_select("Neon");
    frame(cb);
    check(stateField("preset") == "Neon", "picked Neon");
    check(!g_auto && g_look == "neon" && g_level == "medium", "host: look neon, level medium");
    check(g_settings["shader.look"] == "neon", "host saved shader.look = neon");
    check(near(g_params["Contrast"].v[0], expected("Neon", 1, F_Contrast)), "Contrast = Neon Medium");

    // ---- set the level
    tmvs_test_level(static_cast<int32_t>(Intensity::High));
    frame(cb);
    check(g_look == "neon" && g_level == "high" && !g_auto, "host: neon at high (the look passed again, not NULL)");
    check(near(g_params["Contrast"].v[0], expected("Neon", 2, F_Contrast)), "Contrast = Neon High");
    check(g_setLookCalls.back() == "neon|high", "set_look(\"neon\", \"high\")");

    // ---- a change by hand: Custom, the host gets the value, the look stays
    tmvs_test_edit("Contrast", 1.3f);
    frame(cb);
    check(stateField("preset") == "Custom", "an edit makes Custom");
    check(near(g_params["Contrast"].v[0], 1.3f), "host Contrast follows the edit (1.3)");

    // ---- reset
    tmvs_test_reset();
    frame(cb);
    check(stateField("preset") == "Neon", "reset: back to Neon");
    check(near(g_params["Contrast"].v[0], expected("Neon", 2, F_Contrast)), "reset: Contrast = Neon High again");

    // ---- the host changes its params from outside (another look file): put back within 120 frames
    g_params["Contrast"].v[0] = 0.5f;
    frame(cb, 121);
    check(near(g_params["Contrast"].v[0], expected("Neon", 2, F_Contrast)), "a host-side change is undone");

    // ---- Effects off (F7): the passes and tmvs.Enabled
    g_hotkeys[0].cb(g_hotkeys[0].user);
    frame(cb);
    bool allOff = true;
    for (auto& p : g_passes) allOff = allOff && !p.second;
    check(allOff && g_params["Enabled"].v[0] == 0.0f, "F7: every pass off, Enabled = 0");
    g_hotkeys[0].cb(g_hotkeys[0].user);
    frame(cb);
    bool allOn = true;
    for (auto& p : g_passes) allOn = allOn && p.second;
    check(allOn && g_params["Enabled"].v[0] == 1.0f, "F7 again: every pass on, Enabled = 1");
    g_hotkeys[1].cb(g_hotkeys[1].user);
    frame(cb);
    check(tmvs_test_window_open() == 1, "F8 opens the menu window");
    {
        ImGuiWindow* win = ImGui::FindWindowByName("TM Vibrant Shaders");
        check(win && win->Active, "the window is drawn");
        // menu.cpp:3086: 24 px in, 30 % of 1920 clamped to 660..1500 wide, the height less two margins
        check(win && near(win->Pos.x, 24.0f) && near(win->Pos.y, 24.0f) && near(win->Size.x, 660.0f) && near(win->Size.y, 1032.0f),
              "window at (24, 24), 660 x 1032 (" + (win ? std::to_string(win->Size.x) + " x " + std::to_string(win->Size.y) : std::string("-")) + ")");
        check(g_keyboardHeld == 1, "capture_keyboard(1) while the window is open");
        tmvs_test_full(1);
        frame(cb, 2);
        check(win && near(win->Size.x, 1872.0f), "full-screen layout: 1872 wide");
        tmvs_test_full(0);
        frame(cb, 2);
        check(win && near(win->Size.x, 660.0f), "back beside the game: 660 wide");
        // the position stays where it was moved (menu.cpp:3401: placed again only on a new screen size or layout)
        ImGui::SetWindowPos(win, ImVec2(300, 100));
        frame(cb, 2);
        check(win && near(win->Pos.x, 300.0f) && near(win->Pos.y, 100.0f), "a moved window stays where it was put");
        const std::string shareBefore = tmvs_test_share();
        // every page in both bars: round tabs (Stadium) and the side bar (Exchange, Classic)
        for (uint32_t theme : {OTMF_THEME_STADIUM, OTMF_THEME_EXCHANGE, OTMF_THEME_CLASSIC}) {
            g_style.theme = theme;
            for (int page = 0; page < 11; page++) {
                tmvs_test_page(page);
                frame(cb, 2);
            }
        }
        g_style.theme = OTMF_THEME_STADIUM;
        // drawing the pages alone changes nothing: a locked setting shows OpenTMF's state, the look keeps its own value
        check(tmvs_test_share() == shareBefore, "the share code is the same after every page was drawn");
        // MenuPage is TMVS' number of the page (menu.cpp:1171), not its place in the bar; an unknown one is Settings
        tmvs_test_page(ui::kVideo);
        frame(cb, 200);
        check(static_cast<int>(std::atof(g_settings["General.MenuPage"].c_str())) == 7, "the Video page is saved as 7");
        // the host's style is as it was after our window
        ImGui::GetStyle().FrameRounding = 11.0f;
        frame(cb);
        check(near(ImGui::GetStyle().FrameRounding, 11.0f), "the host's ImGui style is untouched");
        // Stadium's glass: TMVS' tint over the blurred game; without a blur from OpenTMF a dense ground
        g_style.theme = OTMF_THEME_STADIUM;
        g_style.menu_blur = 0;
        g_style.menu_tint = {6.0f / 255.0f, 12.0f / 255.0f, 16.0f / 255.0f, 0.62f};
        frame(cb);
        check(groundAlpha() >= 246, "no blur: the window's ground is dense (" + std::to_string(groundAlpha()) + " of 255)");
        g_style.menu_blur = 1;
        frame(cb);
        check(groundAlpha() == 158, "with OpenTMF's blur: TMVS' tint, 62 % (" + std::to_string(groundAlpha()) + " of 255)");
        g_style.menu_blur = 0;
        // a page in a window of its own
        const char* const kStudioWindow = "Studio##tmvsWindow_studio";
        tmvs_test_page(ui::kStudio);
        tmvs_test_detach(ui::kStudio);
        for (uint32_t theme : {OTMF_THEME_EXCHANGE, OTMF_THEME_CLASSIC, OTMF_THEME_STADIUM}) {
            g_style.theme = theme;
            frame(cb, 3);
        }
        check(drawn(kStudioWindow), "Studio is in its own window");
        check(tmvs_test_menu_page() == ui::kShaders, "the menu goes to the first page still in it");
        const ImGuiWindow* studio = ImGui::FindWindowByName(kStudioWindow);
        check(studio && near(studio->Size.x, 560.0f) && near(studio->Size.y, 560.0f) && near(studio->Pos.x, 672.0f) && near(studio->Pos.y, 60.0f),
              "560 x 560 at 35 % of the width");
        tmvs_test_page(0);
        frame(cb);
        g_escape = 2;
        frame(cb, 2);
        check(tmvs_test_window_open() == 0 && g_keyboardHeld == 0, "Esc closes the window and gives the keyboard back");
        frame(cb);
        check(!drawn(kStudioWindow), "a page's window closes with the menu");
        // kept open: it stays, and the keyboard is held only while the pointer is over it (Esc is the game's else)
        cb.shutdown();
        check(g_settings["Windows.studio"].rfind("1,0,0,672,60,560,560,100", 0) == 0, "saved: " + g_settings["Windows.studio"]);
        g_settings["Windows.studio"] = "1,0,1,672,60,560,560,100";
        cb = start(host);
        frame(cb, 3);
        check(drawn(kStudioWindow) && tmvs_test_window_open() == 0 && g_keyboardHeld == 0, "kept open without the menu, the keyboard stays the game's");
        ImGui::GetIO().AddMousePosEvent(800.0f, 300.0f);
        frame(cb, 3);
        check(g_keyboardHeld == 1, "the pointer over it: OpenTMF shows its pointer");
        ImGui::GetIO().AddMousePosEvent(20.0f, 1000.0f);
        frame(cb, 3);
        check(g_keyboardHeld == 0, "the pointer away: the keyboard is free");
        cb.shutdown();
        g_settings.erase("Windows.studio");
        cb = start(host);
        frame(cb, 2);
        // switched off and on: the host has freed the keyboard, the next window asks again
        g_hotkeys[1].cb(g_hotkeys[1].user);
        frame(cb);
        check(g_keyboardHeld == 1, "the window holds the keyboard");
        g_keyboardHeld = 0; // OpenTMF frees it itself
        if (cb.set_enabled) cb.set_enabled(0);
        if (cb.set_enabled) cb.set_enabled(1);
        frame(cb);
        check(tmvs_test_window_open() == 0 && g_keyboardHeld == 0, "off and on: closed and free");
        g_hotkeys[1].cb(g_hotkeys[1].user);
        frame(cb);
        check(g_keyboardHeld == 1, "opened again: held again");
        g_hotkeys[1].cb(g_hotkeys[1].user);
        frame(cb);
        // anti-aliasing off: no MSAA in the host either (plugin.cpp:1962)
        tmvs_test_edit("AntiAliasing", 0.0f);
        frame(cb);
        check(g_params["MSAASamples"].v[0] == 0.0f, "Anti-aliasing off: MSAASamples 0 on the host");
        tmvs_test_edit("AntiAliasing", 1.0f);
        frame(cb);
        check(g_params["MSAASamples"].v[0] == 4.0f, "... and 4 again with it on");
    }
    // ---- the cost per effect: asked for only while it is on screen (auto quality asks only in a race)
    {
        g_gameState = OTMF_STATE_MAIN_MENU;
        if (!tmvs_test_window_open()) g_hotkeys[1].cb(g_hotkeys[1].user);
        tmvs_test_page(0);
        frame(cb, 2);
        check(tmvs_test_window_open() == 1, "the window is open");
        g_timesCalls = 0;
        frame(cb, 3);
        check(g_timesCalls == 0, "Shaders: gpu_times is not asked");
        tmvs_test_page(4);
        frame(cb, 3);
        check(g_timesCalls >= 2 && g_timesCalls <= 3, "Performance: gpu_times once a frame (" + std::to_string(g_timesCalls) + " in 3)");
        tmvs_test_page(0);
        frame(cb, 2);
        const int calls = g_timesCalls;
        frame(cb, 3);
        check(g_timesCalls == calls, "... and not any more on another page");
        g_gameState = OTMF_STATE_SOLO_RACE;
        cost::Times t;
        cost::add(t, "scene/opaque", 3.0f);
        cost::add(t, "tmvs/BilateralBlur", 0.5f);
        cost::add(t, "pack/tmvs-look/bloom-up-1", 0.25f);
        cost::add(t, "host/depth copy", 0.125f);
        check(near(t.total, 0.875f) && near(t.group[1], 0.5f) && near(t.group[16], 0.25f), "costs: the game's own scene is no effect, ours are in their groups");
        // every pass of the pack is in a group
        std::string none;
        for (const auto& p : g_passes) {
            if (cost::groupOfPass(("pack/tmvs-look/" + p.first).c_str()) < 0) none += p.first + " ";
        }
        check(none.empty(), "every pass of the pack counts to an effect" + (none.empty() ? std::string() : ": " + none));
    }

    // ---- photo mode's settings reach the host's keys
    check(g_params["PhotoHideHud"].v[0] == 1.0f && g_params["PhotoAuto"].v[0] == 0.0f && near(g_params["PhotoDof"].v[0], 0.5f) && g_params["PhotoTiles"].v[0] == 2.0f,
          "photo mode: TMVS' defaults on the host");
    tmvs_test_value("General.PhotoHideHud", 0.0f);
    tmvs_test_value("General.PhotoDof", 0.25f);
    frame(cb);
    check(g_params["PhotoHideHud"].v[0] == 0.0f && near(g_params["PhotoDof"].v[0], 0.25f), "photo mode: changes follow");

    // ---- a preset's picture (capture_view)
    {
        tmvs_test_select("Vibrant");
        tmvs_test_edit("Contrast", 1.2f);
        frame(cb);
        check(tmvs_test_save("My look") == 1, "a preset of my own");
        const fs::path jpg = fs::u8path(g_data) / "looks" / "My look.jpg";
        check(tmvs_test_picture("My look") == 0, "no picture yet");
        frame(cb, 30);
        check(g_viewCalls == 0, "the look glides in first: no picture before 0.9 s");
        g_viewResult = OTMF_ERR_WRONG_STATE; // no 3D view yet
        frame(cb, 60);
        check(g_viewCalls > 0 && g_viewCalls < 5 && !fs::exists(jpg), "without a 3D view it waits, and does not ask every frame (" + std::to_string(g_viewCalls) + ")");
        g_viewResult = OTMF_OK;
        frame(cb, 60);
        check(g_viewCb && g_viewW == 768 && g_viewH == 432, "then one picture of 768 x 432 is asked for");
        const int asked = g_viewCalls;
        frame(cb, 3);
        check(g_viewCalls == asked, "one request at a time");
        answerView(OTMF_OK);
        std::vector<unsigned char> rgba;
        int pw = 0, ph = 0;
        check(thumbs::decodeFile(jpg.u8string(), 0, rgba, pw, ph) && pw == 384 && ph == 216 && rgba[1] > 240 && rgba[0] < 12, "saved next to the preset as 384 x 216");
        check(tmvs_test_picture("My look") == 1, "the card shows it");
        frame(cb, 120);
        check(g_viewCalls == asked, "asked once");
        tmvs_test_save("My look");
        frame(cb, 90);
        check(g_viewCalls == asked, "saving changes keeps the picture");
        tmvs_test_request_picture("My look");
        tmvs_test_select("Neon");
        frame(cb, 90);
        check(g_viewCalls == asked, "never with another preset on");
        tmvs_test_select("My look");
        frame(cb, 30);
        check(g_viewCb != nullptr, "Update picture: with the preset on again");
        answerView(OTMF_ERR_WRONG_STATE);
        frame(cb, 60);
        check(g_viewCb != nullptr, "a view that went away: asked again");
        answerView(OTMF_ERR_FAILED);
        const int failed = g_viewCalls;
        frame(cb, 120);
        check(g_viewCalls == failed && fs::exists(jpg), "failed: given up, the old picture stays");
    }

    // ---- Author's Shader: from a map's comments in a race and in the editor, and into the comments
    {
        tmvs_test_auto(0);
        tmvs_test_select("Neon");
        frame(cb);
        check(tmvs_test_authors_shader() == 0, "in a race: no map open in the editor");
        event(cb, OTMF_EVENT_MENU_ENTERED);
        g_inMap = false;
        g_gameState = OTMF_STATE_EDITOR;
        frame(cb);
        check(tmvs_test_authors_shader() == 0, "the editor without a map");
        setMap("EditorMap", "Day", "hello");
        g_inMap = true;
        frame(cb);
        check(tmvs_test_authors_shader() == 1 && g_mapComments.rfind("hello [TMVS", 0) == 0, "Set as Author's Shader: " + g_mapComments.substr(0, 40));
        frame(cb, 2);
        check(stateField("preset") == "Neon", "setting it does not switch the look");
        const std::string tag = g_mapComments;
        const float neon = g_params["Contrast"].v[0];
        g_inMap = false;
        g_gameState = OTMF_STATE_MAIN_MENU;
        frame(cb);
        tmvs_test_select("Aurora");
        setMap("RaceMap", "Day", tag.c_str());
        g_inMap = true;
        g_gameState = OTMF_STATE_SOLO_RACE;
        event(cb, OTMF_EVENT_MAP_LOADED);
        frame(cb);
        // the code in the comments holds each value in a byte (compactTag, as in the mod)
        check(stateField("preset") == "Author's Shader" && std::fabs(g_params["Contrast"].v[0] - neon) < 0.005f, "a race on that map: its look (" + stateField("preset") + ", Contrast " + std::to_string(g_params["Contrast"].v[0]) + ", set with " + std::to_string(neon) + ")");
        g_inMap = false;
        g_gameState = OTMF_STATE_MAIN_MENU;
        event(cb, OTMF_EVENT_MENU_ENTERED);
        frame(cb);
        check(stateField("preset") == "Aurora", "back in the menu: your own look");
        setMap("EditorMap", "Day", tag.c_str());
        g_inMap = true;
        g_gameState = OTMF_STATE_EDITOR;
        frame(cb);
        check(stateField("preset") == "Author's Shader", "opened in the editor: its look too");
        g_inMap = false;
        g_gameState = OTMF_STATE_MAIN_MENU;
        frame(cb);
        check(stateField("preset") == "Aurora", "the editor closed: your own look");
        setMap("DayMap", "Day");
        g_inMap = true;
        g_gameState = OTMF_STATE_SOLO_RACE;
        event(cb, OTMF_EVENT_MAP_LOADED);
        tmvs_test_auto(1);
        frame(cb);
    }

    // ---- resource packs: the ZIPs of the player's folder, the choices as OpenTMF reads them (whole numbers)
    {
        const std::vector<packs::Pack> found = packs::scan(g_game.user_folder);
        check(found.size() == 3 && found[0].environment == "Island" && found[1].file == "Night Lights HD.zip" && found[1].name == "Night Lights HD" &&
                  found[2].file == "Stadium Clean.ZIP" && found[2].detail == "0.0 MB, downloaded for a map",
              "three packs, no other file (" + std::to_string(found.size()) + ")");
        check(packs::environments(found) == std::vector<std::string>({"Stadium", "Island"}), "Stadium first, then Island");
        check(packs::scan("").empty() && packs::scan(g_data + "/nothing").empty(), "no folder: no packs");
        tmvs_test_page(8);
        frame(cb, 2);
        tmvs_test_value("ResourcePacks.ReplaceMapMod", 0.0f);
        tmvs_test_value("ResourcePacks.Stadium.PerMood", 1.0f);
        tmvs_test_text("ResourcePacks.Stadium.Night", "Night Lights HD.zip");
        frame(cb, 120);
        check(g_settings["ResourcePacks.ReplaceMapMod"] == "0" && g_settings["ResourcePacks.Stadium.PerMood"] == "1" &&
                  g_settings["ResourcePacks.Stadium.Night"] == "Night Lights HD.zip",
              "saved as 0, 1 and the ZIP's name");
        tmvs_test_text("ResourcePacks.Stadium.Night", "");
        frame(cb, 120);
        check(g_settings["ResourcePacks.Stadium.Night"].empty(), "Map's own again: saved as nothing");
        tmvs_test_page(0);
    }

    g_hotkeys[1].cb(g_hotkeys[1].user);
    frame(cb);
    checkKeys();
    g_hotkeys[1].cb(g_hotkeys[1].user);
    frame(cb);
    g_hotkeys[1].cb(g_hotkeys[1].user);
    frame(cb);
    check(tmvs_test_window_open() == 0 && g_keyboardHeld == 0, "F8 again closes it");

    // ---- restart: the choice stays (presets per map type off, so the pick is not a per-map pick)
    tmvs_test_auto(0);
    tmvs_test_select("Aurora");
    tmvs_test_level(static_cast<int32_t>(Intensity::Low));
    frame(cb);
    cb.shutdown();
    g_attached = false;
    g_look = "vibrant"; // a fresh host: its own default until the plugin says otherwise
    g_auto = true;
    cb = start(host);
    g_attached = true;
    frame(cb, 2);
    check(stateField("preset") == "Aurora" && stateField("intensity") == "low" && stateField("auto") == "0", "restart: Aurora, Low, per map type off");
    check(g_look == "aurora" && g_level == "low" && !g_auto, "restart: host aurora at low");
    check(near(g_params["Contrast"].v[0], expected("Aurora", 0, F_Contrast)), "restart: Contrast = Aurora Low");

    // ---- presets per map type: a night map, then auto on the host
    tmvs_test_auto(1);
    tmvs_test_level(static_cast<int32_t>(Intensity::Medium));
    setMap("NightMap", "Night");
    event(cb, OTMF_EVENT_MAP_LOADED);
    frame(cb);
    check(stateField("preset") == "Night" && stateField("mood") == moodName(Mood::Night), "night map: Night preset");
    check(g_auto && g_look == "night" && g_level == "medium", "host: auto (night), medium");
    check(near(g_params["Contrast"].v[0], expected("Night", 1, F_Contrast)), "Contrast = Night Medium");
    setMap("SunsetMap", "Sunset");
    event(cb, OTMF_EVENT_MAP_LOADED);
    frame(cb);
    check(stateField("preset") == "Golden Hour" && g_auto && g_look == "golden-hour", std::string("sunset map: Golden Hour, host auto (") + tmvs_test_state() + ", host " + g_look + ")");

    check(near(g_params["Contrast"].v[0], expected("Golden Hour", 1, F_Contrast)), "Contrast = Golden Hour Medium");

    // ---- no param the pack lacks, no wrong type
    std::string wrong;
    for (auto& kv : g_wrongType) wrong += kv.first + " ";
    check(g_wrongType.empty(), "every param set with its plugin.json type" + (wrong.empty() ? std::string() : ": " + wrong));
    cb.shutdown();

    // ---- an OpenTMF without capture_keyboard: the window opens, Esc stays the game's (the window ignores it)
    {
        OtmfHostApi plain = makeHostKeys(false);
        g_keyboardCalls = 0;
        cb = start(plain);
        g_hotkeys[1].cb(g_hotkeys[1].user);
        frame(cb, 2);
        g_escape = 2;
        frame(cb, 2);
        check(tmvs_test_window_open() == 1 && g_keyboardCalls == 0, "without capture_keyboard: no call, Esc does not close");
        cb.shutdown();
    }

    // ---- an OpenTMF before ABI 1.1: shader_load_look with <look>-<level>
    g_attached = true;
    g_loadLookCalls.clear();
    OtmfHostApi old = makeHost(false);
    cb = start(old);
    tmvs_test_auto(0);
    tmvs_test_select("Dreamy");
    tmvs_test_level(static_cast<int32_t>(Intensity::Extreme));
    frame(cb, 2);
    check(!g_loadLookCalls.empty() && g_loadLookCalls.back() == "dreamy-extreme", "ABI 1.0: shader_load_look(\"dreamy-extreme\")");
    check(near(g_params["Contrast"].v[0], expected("Dreamy", 3, F_Contrast)), "ABI 1.0: Contrast = Dreamy Extreme");
    cb.shutdown();

    hostListTests();
    videoTests();
    clipsTests();
    lockTests();
    togetherTests();
    switchedOffClipsTests();
    raceTests();
    photoTests();
    autoQualityTests();
    widgetTests();
    reviewTests(exeDir);
    check(g_wrongType.empty(), "still every param with its type");

    ImGui::DestroyContext();
    std::printf("%s (%d failed)\n", g_failures ? "FAILED" : "passed", g_failures);
    return g_failures ? 1 : 0;
}
