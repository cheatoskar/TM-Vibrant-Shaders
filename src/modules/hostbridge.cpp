#include "modules/hostbridge.h"
#include "modules/modules.h"
#include "clips/clips.h"
#include "clips/settings.h"
#include "config.h"
#include "engine.h"
#include "hook.h"
#include "horizon.h"
#include "keys.h"
#include "log.h"
#include "menu.h"
#include "overlay.h"
#include "plugin.h"
#include "imgui.h"
#include "horizon_plugin.h"
#ifndef HORIZON_HOST_FLAG_PHOTO
#define HORIZON_HOST_FLAG_PHOTO 0x02u // host ABI minor 10: photo mode, every widget hidden (older hosts ignore it)
#endif
#include "horizon_imgui.h" // HZ_ICON_*
#include <windows.h>
#include <d3d9.h>
#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

namespace tmshaders {
namespace hostbridge {
namespace {

using modules::Id;

struct Slot {
    const HorizonHostApi* host = nullptr; // Init .. Shutdown
    bool attached = false;
    bool enabled = false;
    std::vector<std::string> panels; // keys registered
    uint32_t flagSet = 0;            // our host flags (capture, photo) that are on through this module
};
Slot g_slots[modules::kCount];

bool g_claimed = false;   // claimInstance ran
bool g_refused = false;   // the standalone DLL runs here: the modules stay off
std::string g_owner;      // which copy runs (for the refused note)
bool g_booted = false;
std::wstring g_dataRoot;  // setDataRoot (tests)
ImGuiMemAllocFunc g_hostAlloc = nullptr;
ImGuiMemFreeFunc g_hostFree = nullptr;
void* g_hostAllocUser = nullptr;
bool g_captureWanted = false; // horizon::capture's last answer (the flag follows the pre_present module)
bool g_photoWanted = false;   // horizon::photoMode's last answer (HORIZON_HOST_FLAG_PHOTO, same module)
float g_lastUiScale = 0.0f;   // what the last page drawn for the host got (ABI 1.4 ui_metrics; the tests read it)
float g_lastUiRoom = 0.0f;
int g_lastTheme = 0;         // ... and its theme (menu::Theme::Kind)

bool validModule(int module) {
    return module >= 0 && module < modules::kCount;
}

// The module whose device calls the core takes: the lowest attached one (device, Reset), the lowest
// attached and enabled one (pre_present: the host calls it only for enabled plugins).
int deviceOwner() {
    for (int i = 0; i < modules::kCount; i++) {
        if (g_slots[i].attached) return i;
    }
    return -1;
}

int presentOwner() {
    for (int i = 0; i < modules::kCount; i++) {
        if (g_slots[i].attached && g_slots[i].enabled) return i;
    }
    return -1;
}

const HorizonHostApi* anyHost() {
    const int owner = presentOwner() >= 0 ? presentOwner() : deviceOwner();
    return owner >= 0 ? g_slots[owner].host : nullptr;
}

void hostLog(int module, int level, const char* text) {
    if (validModule(module) && g_slots[module].host) g_slots[module].host->log(g_slots[module].host->plugin, level, "%s", text);
}

int moduleOf(void* user) {
    return static_cast<int>(reinterpret_cast<intptr_t>(user));
}

// --- Device callbacks (HorizonDeviceCallbacks), registered by every module ---------------------

void HORIZON_CALL devCreated(void*, void* device, void* params) {
    // Every module's call: the same device again is ignored (hook::hostedDeviceCreated).
    hook::hostedDeviceCreated(static_cast<IDirect3DDevice9*>(device), static_cast<const D3DPRESENT_PARAMETERS*>(params));
}

void HORIZON_CALL devAdjust(void* user, void* params) {
    if (moduleOf(user) == deviceOwner()) hook::hostedAdjustPresentParams(static_cast<D3DPRESENT_PARAMETERS*>(params));
}

void HORIZON_CALL devBeforeReset(void* user, void* device) {
    if (moduleOf(user) == deviceOwner()) hook::hostedBeforeReset(static_cast<IDirect3DDevice9*>(device));
}

void HORIZON_CALL devAfterReset(void* user, void* device, int32_t hr) {
    if (moduleOf(user) == deviceOwner()) hook::hostedAfterReset(static_cast<IDirect3DDevice9*>(device), static_cast<HRESULT>(hr));
}

void closeHostMenuIfAsked(int module);

void HORIZON_CALL devPrePresent(void* user, void* device) {
    if (moduleOf(user) != presentOwner()) return;
    closeHostMenuIfAsked(moduleOf(user));
    hook::hostedPresent(static_cast<IDirect3DDevice9*>(device));
}

// ABI minor 3: right after the game's Present. Ends the host's own drawing (hook::hostedPostPresent).
void HORIZON_CALL devPostPresent(void* user, void* device, int32_t) {
    if (moduleOf(user) == presentOwner()) hook::hostedPostPresent(static_cast<IDirect3DDevice9*>(device));
}

// --- Horizon's interface state and capture flag for src/horizon.cpp --------------------------

uint32_t hostedUiState() {
    const HorizonHostApi* host = anyHost();
    return host && host->menu_open && host->menu_open() ? horizon::kMenuOpen : 0u;
}

// The flag is set through the module that takes pre_present; a module that stops being it takes its
// flag back.
void syncCaptureFlag() {
    const int owner = presentOwner();
    for (int i = 0; i < modules::kCount; i++) {
        Slot& s = g_slots[i];
        // photo mode sets both bits: a host before ABI minor 10 then hides what it hid before (capture), a newer one
        // every widget, panel and toast (photo)
        const uint32_t want = i != owner ? 0u
                              : (g_captureWanted || g_photoWanted ? HORIZON_HOST_FLAG_CAPTURE : 0u) | (g_photoWanted ? HORIZON_HOST_FLAG_PHOTO : 0u);
        if (s.flagSet == want || !s.host) continue;
        for (uint32_t bit : {HORIZON_HOST_FLAG_CAPTURE, HORIZON_HOST_FLAG_PHOTO})
            if ((s.flagSet & bit) != (want & bit)) s.host->set_host_flag(s.host->plugin, bit, (want & bit) ? 1 : 0);
        s.flagSet = want;
    }
}

void hostedCapture(bool active) {
    g_captureWanted = active;
    syncCaptureFlag();
}

void hostedPhoto(bool on) {
    g_photoWanted = on;
    syncCaptureFlag();
}

// --- Hotkeys --------------------------------------------------------------------------------

enum HotkeyKind : int { kKey = 0, kKeyShifted = 1, kClip = 2, kOpenPage = 3, kFullMenu = 4 };

// The full menu asked for while Horizon's menu shows (the module page's button): Horizon's menu is closed at
// the next pre_present (open_page on an open menu closes it), so ours is not hidden behind it.
bool g_closeHostMenu = false;

// Horizon Host 0.2 with plugin ABI 1.3 (docs/plugin-abi.md "ABI 1.3", docs/spec-open-page.md):
// open_page(plugin, panel_key) opens Horizon's menu on the plugin's page (again: closes it). It is the first
// 1.3 field, right after the 1.2 table. Null on an older host.
typedef HorizonResult(HORIZON_CALL* OpenPageFn)(HorizonPluginHandle plugin, const char* panelKey);
OpenPageFn openPageOf(const HorizonHostApi* host) {
    if (!host || host->abi_minor < 3 || host->size < offsetof(HorizonHostApi, open_page) + sizeof(OpenPageFn)) return nullptr;
    return host->open_page;
}

void HORIZON_CALL onHotkey(void* user) {
    const intptr_t v = reinterpret_cast<intptr_t>(user);
    const int kind = static_cast<int>(v >> 16), value = static_cast<int>(v & 0xffff);
    if (kind == kKey) keys::push(static_cast<keys::Action>(value));
    else if (kind == kKeyShifted) keys::pushShifted(static_cast<keys::Action>(value));
    else if (kind == kClip) clips::run(static_cast<clips::Action>(value));
    else if (kind == kOpenPage && value >= 0 && value < modules::kCount && g_slots[value].host) {
        if (OpenPageFn open = openPageOf(g_slots[value].host)) open(g_slots[value].host->plugin, nullptr);
    } else if (kind == kFullMenu) {
        overlay::toggleHostedMenu("its hotkey in Horizon's table");
        if (overlay::hostedMenuOpen()) g_closeHostMenu = true;
    }
}

// Horizon's menu closed for our full menu (g_closeHostMenu), on the game thread between frames.
void closeHostMenuIfAsked(int module) {
    if (!g_closeHostMenu) return;
    g_closeHostMenu = false;
    const HorizonHostApi* host = g_slots[module].host;
    if (!host || !host->menu_open || !host->menu_open()) return;
    if (OpenPageFn open = openPageOf(host)) open(host->plugin, nullptr);
}

void* hotkeyUser(int kind, int value) {
    return reinterpret_cast<void*>(static_cast<intptr_t>((kind << 16) | value));
}

// The key a 1.5 settings.ini (or the defaults) gives an action, as Horizon's key text.
std::string keyOf(keys::Action a) {
    return keys::name(keys::get(a));
}

void registerHotkeys(int module) {
    const HorizonHostApi* host = g_slots[module].host;
    int wanted = 0, done = 0;
    auto add = [&](const char* action, const char* name, const std::string& key, void* user) {
        wanted++;
        if (host->register_hotkey(host->plugin, action, name, key.c_str(), onHotkey, user) > 0) done++;
    };
    auto addKey = [&](const char* action, const char* name, keys::Action a) {
        if (!keys::info(a).available) return;
        add(action, name, keyOf(a), hotkeyUser(kKey, static_cast<int>(a)));
    };
    if (module == modules::kShaders) {
        // The 1.5 menu key (F8, or F5 next to CenterSpeed, or yours) opens TMVS's own full menu over the game, as
        // without Horizon; Shift+ it opens TMVS's page in Horizon's menu, where the host can do that.
        const std::string menuKey = keyOf(keys::Action::Menu);
        add("full-menu", "TMVS menu", menuKey, hotkeyUser(kFullMenu, module));
        if (openPageOf(host)) add("menu", "Open TMVS page", menuKey.empty() ? std::string() : "Shift+" + menuKey, hotkeyUser(kOpenPage, module));
        addKey("effects", "Effects on/off", keys::Action::Effects);
        addKey("photo-split", "Compare split", keys::Action::PhotoSplit);
        addKey("reload", "Reload shaders", keys::Action::Reload);
        addKey("trace", "Trace", keys::Action::Trace);
    } else if (module == modules::kCapture) {
        addKey("photo", "Photo mode", keys::Action::Photo);
        addKey("photo-panel", "Photo panel", keys::Action::PhotoPanel);
        addKey("capture", "Photo / capture", keys::Action::Capture);
        // Shift+ the capture key: a hi-res photo in photo mode. Its own entry, so it can be rebound.
        const std::string capture = keyOf(keys::Action::Capture);
        add("photo-hires", "Hi-res photo", capture.empty() ? std::string() : "Shift+" + capture,
            hotkeyUser(kKeyShifted, static_cast<int>(keys::Action::Capture)));
        // The clips' keys from clips.ini (1.5's Clips page set them there).
        clips::Settings cs;
        clips::load(cs);
        add("clip-last-run", "Save last run", cs.lastRunKey, hotkeyUser(kClip, static_cast<int>(clips::Action::SaveLastRun)));
        add("clip-run-so-far", "Save run so far", cs.runSoFarKey, hotkeyUser(kClip, static_cast<int>(clips::Action::SaveRunSoFar)));
        add("clip-last", "Save last seconds", cs.saveKey, hotkeyUser(kClip, static_cast<int>(clips::Action::SaveLast)));
    }
    if (wanted) {
        char line[160];
        snprintf(line, sizeof(line), "%d of %d hotkeys registered (the keys from settings.ini and clips.ini)", done, wanted);
        hostLog(module, done == wanted ? HORIZON_LOG_INFO : HORIZON_LOG_WARN, line);
        TMVS_LOG("modules: %s: %s", modules::pluginId(static_cast<Id>(module)), line);
    }
}

// --- Panels -----------------------------------------------------------------------------------

struct PanelPage {
    int module;
    int page; // menu::pages
    const char* key;
    const char* title;
    uint32_t icon;
};

const PanelPage kPanels[] = {
    {modules::kShaders, menu::pages::kShaders, "shaders", "Shaders", HZ_ICON_LAYERS},
    {modules::kShaders, menu::pages::kCustomize, "customize", "Customize", HZ_ICON_SLIDERS_HORIZONTAL},
    {modules::kShaders, menu::pages::kStudio, "studio", "Studio", HZ_ICON_LAYOUT_GRID},
    {modules::kShaders, menu::pages::kMaps, "maps", "Maps", HZ_ICON_MAP},
    {modules::kShaders, menu::pages::kPerformance, "performance", "Performance", HZ_ICON_MONITOR},
    {modules::kShaders, menu::pages::kMisc, "misc", "Misc", HZ_ICON_FLAG},
    {modules::kShaders, menu::pages::kAbout, "about", "About", HZ_ICON_INFO},
    {modules::kCapture, menu::pages::kClips, "clips", "Clips", HZ_ICON_FILM},
    {modules::kCapture, menu::pages::kVideo, "video", "Video", HZ_ICON_PLAY},
};

// Each module's Settings tab (DrawMenu).
int settingsPage(int module) {
    switch (module) {
    case modules::kShaders: return menu::pages::kSettings;
    case modules::kCapture: return menu::pages::kCaptureSettings;
    case modules::kUpscaling: return menu::pages::kUpscaling;
    case modules::kPacks: return menu::pages::kPacks;
    default: return -1;
    }
}

// Our own ImGui context and allocator while one of the host's draws borrows the globals.
struct OwnContext {
    ImGuiContext* context;
    ImGuiMemAllocFunc alloc;
    ImGuiMemFreeFunc free;
    void* user;
};

void restoreOwn(const OwnContext* own) {
    ImGui::SetCurrentContext(own->context);
    ImGui::SetAllocatorFunctions(own->alloc, own->free, own->user);
}

// The draw, with our context given back however it ends. Horizon Host 0.3 catches an exception in a
// plugin's DrawMenu or panel (C++ or an access violation), switches the plugin off and draws on: without
// the __finally our DLL's ImGui would keep pointing at the host's context, and our own menu, toasts and
// photo hints would draw into it. No C++ objects in this function (__try).
void drawGuarded(const OwnContext* own, void (*draw)(void*), void* arg) {
    __try {
        draw(arg);
    } __finally {
        if (AbnormalTermination()) overlay::abortPageForHorizon();
        restoreOwn(own);
    }
}

// The host calls this inside its own ImGui frame: its context lives in the host's copy of Dear ImGui.
// Ours (this DLL's) is pointed at it, with the host's allocator, for the draw only (memory either side
// allocates in that context is freed by the host), and given back its own afterwards.
template <typename Fn>
void inHostContext(const HorizonHostApi* host, Fn draw) {
    if (!host || !g_hostAlloc) return;
    OwnContext own{ImGui::GetCurrentContext(), nullptr, nullptr, nullptr};
    ImGui::GetAllocatorFunctions(&own.alloc, &own.free, &own.user);
    ImGui::SetAllocatorFunctions(g_hostAlloc, g_hostFree, g_hostAllocUser);
    ImGui::SetCurrentContext(static_cast<ImGuiContext*>(host->imgui_context()));
    drawGuarded(&own, [](void* fn) { (*static_cast<Fn*>(fn))(); }, &draw);
}

// The host's title font for our headings (its atlas: ours can't be drawn into its lists), null before
// its first frame or from a host without one.
ImFont* hostTitleFont(const HorizonHostApi* host) {
    const HorizonStyle* style = host && host->style ? host->style() : nullptr;
    if (!style || style->size < offsetof(HorizonStyle, font_title) + sizeof(void*)) return nullptr;
    return static_cast<ImFont*>(style->font_title);
}

// Horizon Host 0.3 with plugin ABI 1.4 (docs/plugin-abi.md "ABI 1.4"): the menu size, the player's
// content scale and the room of the container calling us right now (the menu page, a popped-out panel,
// a free plugin window; the host sets page_w/page_h before each call). Null on an older host.
const HorizonUiMetrics* uiMetricsOf(const HorizonHostApi* host) {
    if (!host || host->abi_minor < 4 || host->size < offsetof(HorizonHostApi, ui_metrics) + sizeof(void*) || !host->ui_metrics) return nullptr;
    const HorizonUiMetrics* m = host->ui_metrics();
    return m && m->size >= sizeof(HorizonUiMetrics) ? m : nullptr;
}

// The host's UI scale: ui_metrics (1.4), else its style's scale (screen height / 1080), else 0 (ours).
float hostScale(const HorizonHostApi* host) {
    if (const HorizonUiMetrics* m = uiMetricsOf(host)) return m->scale;
    const HorizonStyle* style = host && host->style ? host->style() : nullptr;
    if (style && style->size >= offsetof(HorizonStyle, scale) + sizeof(float)) return style->scale;
    return 0.0f;
}

// Horizon Host 0.3.3 with plugin ABI 1.8: the player's theme (Stadium or Exchange) as style fields after the 1.7
// ones; it switches live, so it is read for every draw. An older host: kind None, the pages keep our own look.
menu::Theme themeOf(const HorizonHostApi* host) {
    menu::Theme t;
    const HorizonStyle* s = host && host->style ? host->style() : nullptr;
    if (!HORIZON_STYLE_HAS(s, font_small)) return t;
    // Classic: the host's look before the themes; our pages keep theirs (as with an older host).
    if (s->theme == HORIZON_THEME_CLASSIC) return t;
    t.kind = s->theme == HORIZON_THEME_EXCHANGE ? menu::Theme::Exchange : menu::Theme::Stadium; // unknown: Stadium, as the host
    auto v = [](const HorizonColor& c) { return ImVec4(c.r, c.g, c.b, c.a); };
    t.accent = v(s->accent);
    t.accent2 = v(s->accent2);
    t.accentDeep = v(s->accent_deep);
    t.accentInk = v(s->accent_ink);
    t.text = v(s->text);
    t.text2 = v(s->text2);
    t.muted = v(s->muted);
    t.line = v(s->line);
    t.surface = v(s->surface);
    t.surface3 = v(s->surface3);
    t.field = v(s->field);
    t.fieldBorder = v(s->field_border);
    t.button = v(s->button);
    t.buttonHover = v(s->button_hover);
    t.radiusSm = s->radius_sm;
    t.radius = s->radius;
    t.radiusPill = s->radius_pill;
    t.fontBody = static_cast<ImFont*>(s->font_body);
    t.fontLabel = static_cast<ImFont*>(s->font_label);
    t.fontSmall = static_cast<ImFont*>(s->font_small);
    // ABI 1.9: the menu's glass. menu_blur is this frame's game picture, blurred, while the player has Blur on
    // (NULL otherwise: the tint alone); menu_tint goes over it.
    if (HORIZON_STYLE_HAS(s, menu_blur)) {
        t.tint = v(s->menu_tint);
        t.blur = reinterpret_cast<ImTextureID>(s->menu_blur);
    }
    if (HORIZON_STYLE_HAS(s, font_display)) t.fontDisplay = static_cast<ImFont*>(s->font_display);
    return t;
}

// The player's theme in the host as the F8 menu's numbers (the overlay windows: split times, Session, minimap).
int themeChoiceOf(const HorizonHostApi* host) {
    const HorizonStyle* s = host && host->style ? host->style() : nullptr;
    if (!HORIZON_STYLE_HAS(s, font_small)) return -1;
    return s->theme == HORIZON_THEME_CLASSIC ? menu::kThemeClassic : (s->theme == HORIZON_THEME_EXCHANGE ? menu::kThemeExchange : menu::kThemeStadium);
}

// Horizon Host with plugin ABI 1.9: select_panel shows another panel of the plugin's page without opening or
// closing the menu (Stadium's round tabs). Null on an older host.
typedef HorizonResult(HORIZON_CALL* SelectPanelFn)(HorizonPluginHandle plugin, const char* panelKey);
SelectPanelFn selectPanelOf(const HorizonHostApi* host) {
    if (!host || host->abi_minor < 9 || host->size < offsetof(HorizonHostApi, select_panel) + sizeof(SelectPanelFn)) return nullptr;
    return host->select_panel;
}

const HorizonHostApi* g_drawHost = nullptr; // the host whose page is being drawn (for selectPage)
int g_drawModule = -1;

// menu::Host::selectPage while a page is drawn for the host: the TMVS module's panel of that page (its Settings
// page: ""), shown through select_panel. False: no such panel or an older host (the tabs switch inside).
bool selectPage(int page) {
    if (g_drawModule != modules::kShaders) return false;
    const SelectPanelFn select = selectPanelOf(g_drawHost);
    if (!select) return false;
    const char* key = page == settingsPage(modules::kShaders) ? "" : nullptr;
    for (const PanelPage& p : kPanels)
        if (p.module == modules::kShaders && p.page == page) key = p.key;
    return key && select(g_drawHost->plugin, key) == HORIZON_OK;
}

// ready: overlay::readyForHorizon(), asked in our own context before the switch.
void drawPage(int module, int page, bool ready, const HorizonHostApi* host) {
    const HorizonUiMetrics* m = uiMetricsOf(host);
    const float room = m && m->page_w > 0.0f ? m->page_w : 0.0f;
    g_lastUiScale = hostScale(host);
    g_lastUiRoom = room;
    const menu::Theme theme = themeOf(host);
    g_lastTheme = theme.kind;
    if (!ready) ImGui::TextDisabled("Starts with the game's first frame.");
    g_drawHost = host;
    g_drawModule = module;
    const bool drawn = overlay::drawPageForHorizon(page, hostTitleFont(host), g_lastUiScale, room, &theme, selectPage);
    g_drawHost = nullptr;
    g_drawModule = -1;
    if (!drawn) ImGui::TextDisabled("Not available in this game.");
}

void HORIZON_CALL drawPanel(void* user) {
    const PanelPage& p = kPanels[reinterpret_cast<intptr_t>(user)];
    const bool ready = overlay::readyForHorizon();
    const HorizonHostApi* host = g_slots[p.module].host;
    inHostContext(host, [&p, ready, host] {
        drawPage(p.module, p.page, ready, host);
        if (ImGui::GetIO().WantTextInput) engine::hostTyping(); // the host's io: its text field has the keys
    });
}

void registerPanels(int module) {
    const HorizonHostApi* host = g_slots[module].host;
    for (size_t i = 0; i < sizeof(kPanels) / sizeof(kPanels[0]); i++) {
        const PanelPage& p = kPanels[i];
        if (p.module != module) continue;
        HorizonPanelDef def{};
        def.size = sizeof(def);
        def.key = p.key;
        def.title = p.title;
        def.icon = p.icon;
        // TMVS's page draws its own round tabs in Stadium (ABI 1.9): the host leaves out its tab strip there. An
        // older host ignores the bit.
        def.flags = HORIZON_PANEL_MENU_PAGE | (module == modules::kShaders ? HORIZON_PANEL_OWN_TABS : 0u);
        def.draw = drawPanel;
        def.user = reinterpret_cast<void*>(static_cast<intptr_t>(i));
        if (host->register_panel(host->plugin, &def) == HORIZON_OK) g_slots[module].panels.push_back(p.key);
    }
}

// --- Module states -----------------------------------------------------------------------------

// What the core's features follow, after every attach, detach and switch.
void apply() {
    if (!g_booted) return;
    Config::get().setShadersBlocked(!modules::on(modules::kShaders));
    if (modules::attached(modules::kCapture)) plugin::startClips();
    clips::setAllowed(modules::on(modules::kCapture));
    syncCaptureFlag();
    (void)modules::takeChanges();
}

bool checkHost(const HorizonHostApi* host) {
    return host && host->abi == HORIZON_ABI && host->abi_minor >= 2 && host->size >= offsetof(HorizonHostApi, host_flags) + sizeof(void*) &&
           host->register_panel && host->set_host_flag && host->set_device_callbacks && host->register_hotkey;
}

bool checkImGui(const HorizonHostApi* host) {
    if (!host->imgui_version || host->imgui_version() != IMGUI_VERSION_NUM || !host->imgui_context || !host->imgui_allocators) return false;
    void* alloc = nullptr;
    void* release = nullptr;
    void* user = nullptr;
    host->imgui_allocators(&alloc, &release, &user);
    if (!alloc || !release) return false;
    g_hostAlloc = reinterpret_cast<ImGuiMemAllocFunc>(alloc);
    g_hostFree = reinterpret_cast<ImGuiMemFreeFunc>(release);
    g_hostAllocUser = user;
    return true;
}

DWORD WINAPI precompile(LPVOID) {
    plugin::boot(); // booted already: the shaders compiled ahead, on this thread (the game doesn't wait)
    return 0;
}

// The first attach: TM Vibrant Shaders for this process, booted as Horizon modules.
bool claimAndBoot(const HorizonHostApi* host) {
    if (!g_claimed) {
        g_claimed = true;
        if (!g_dataRoot.empty()) {
            log::setDataDir(g_dataRoot + L"\\TMVS");
            clips::setDocumentsRoot(g_dataRoot);
        }
        modules::setHosted();
        if (!plugin::claimInstance()) {
            g_refused = true;
            g_owner = plugin::activeOwner();
            char line[200];
            snprintf(line, sizeof(line), "TM Vibrant Shaders already runs in this game as %s: it stays in charge, the modules stay off",
                     g_owner.c_str());
            host->log(host->plugin, HORIZON_LOG_WARN, "%s", line);
            return false;
        }
        plugin::ensureBooted();
        g_booted = true;
        if (HANDLE thread = CreateThread(nullptr, 0, precompile, nullptr, 0, nullptr)) CloseHandle(thread);
        keys::setHostOwned(true);
        clips::setHostKeys(true);
        horizon::useHosted(hostedUiState, hostedCapture, 0);
        horizon::useHostedPhoto(hostedPhoto);
        TMVS_LOG("modules: Horizon Host's plugin API %u.%u: pages as its panels, hotkeys in its table, the F8 menu off", host->abi,
                 host->abi_minor);
    }
    return !g_refused;
}

} // namespace

int attach(int module, const HorizonHostApi* host) {
    if (!validModule(module)) return kBadModule;
    if (!checkHost(host)) return kOldHost;
    if (g_slots[module].attached) return kAlready;
    if (!checkImGui(host)) {
        host->log(host->plugin, HORIZON_LOG_ERROR, "Dear ImGui differs: the host's %d, ours %d", host->imgui_version ? host->imgui_version() : 0,
                  IMGUI_VERSION_NUM);
        return kImGuiDiffers;
    }
    Slot& slot = g_slots[module];
    slot.host = host; // also when refused: DrawMenu says why
    if (!claimAndBoot(host)) return kStandaloneActive;
    slot.attached = true;
    slot.enabled = true; // the host loads (and calls Init for) enabled plugins only
    modules::setAttached(static_cast<Id>(module), true);
    modules::setEnabled(static_cast<Id>(module), true);

    HorizonDeviceCallbacks dev{};
    dev.size = sizeof(dev);
    dev.user = reinterpret_cast<void*>(static_cast<intptr_t>(module));
    dev.device_created = devCreated;
    dev.adjust_present_params = devAdjust;
    dev.before_reset = devBeforeReset;
    dev.after_reset = devAfterReset;
    dev.pre_present = devPrePresent;
    // A host of ABI minor 3 or later calls post_present: the draws between pre_present and it are its
    // interface's (hook::setHostPostPresent). An older one never calls it, then nothing is fenced.
    const bool postPresent = host->abi_minor >= 3;
    if (postPresent) dev.post_present = devPostPresent;
    hook::setHostPostPresent(postPresent);
    host->set_device_callbacks(host->plugin, &dev); // a device there already: device_created comes now
    registerHotkeys(module);
    registerPanels(module);
    apply();
    TMVS_LOG("modules: %s attached (%zu panels)", modules::pluginId(static_cast<Id>(module)), slot.panels.size());
    return kAttached;
}

void detach(int module) {
    if (!validModule(module)) return;
    Slot& slot = g_slots[module];
    if (slot.host && slot.attached) {
        for (const std::string& key : slot.panels) slot.host->unregister_panel(slot.host->plugin, key.c_str());
        for (uint32_t bit : {HORIZON_HOST_FLAG_CAPTURE, HORIZON_HOST_FLAG_PHOTO})
            if (slot.flagSet & bit) slot.host->set_host_flag(slot.host->plugin, bit, 0);
        slot.host->set_device_callbacks(slot.host->plugin, nullptr);
    }
    const bool was = slot.attached;
    slot = Slot();
    if (!was) return;
    modules::setAttached(static_cast<Id>(module), false);
    modules::setEnabled(static_cast<Id>(module), false);
    apply();
    TMVS_LOG("modules: %s detached", modules::pluginId(static_cast<Id>(module)));
}

void setEnabled(int module, bool enabled) {
    if (!validModule(module) || !g_slots[module].attached || g_slots[module].enabled == enabled) return;
    g_slots[module].enabled = enabled;
    modules::setEnabled(static_cast<Id>(module), enabled);
    apply();
    TMVS_LOG("modules: %s switched %s in the Horizon menu", modules::pluginId(static_cast<Id>(module)), enabled ? "on" : "off");
}

void drawMenu(int module) {
    if (!validModule(module)) return;
    const HorizonHostApi* host = g_slots[module].host;
    const bool ready = !g_refused && overlay::readyForHorizon();
    inHostContext(host, [module, ready, host] {
        if (g_refused) {
            ImGui::TextWrapped("TM Vibrant Shaders already runs in this game as %s. That copy stays in charge (its menu is F8); "
                               "these modules stay off.",
                               g_owner.c_str());
            ImGui::TextDisabled("Remove one of the two to use the other.");
            return;
        }
        if (module == modules::kShaders && ready) {
            if (ImGui::Button("Open full menu")) {
                overlay::toggleHostedMenu("the button on the TMVS page");
                if (overlay::hostedMenuOpen()) g_closeHostMenu = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("TMVS's own menu over the game. Esc closes it.");
        }
        drawPage(module, settingsPage(module), ready, host);
        if (ImGui::GetIO().WantTextInput) engine::hostTyping(); // the host's io: its text field has the keys
    });
}

int hostThemeChoice() {
    return themeChoiceOf(anyHost());
}

bool setDataRoot(const wchar_t* root) {
    if (g_claimed || !root) return false;
    g_dataRoot = root;
    return true;
}

std::string query() {
    char text[512];
    const Config& config = Config::get();
    snprintf(text, sizeof(text),
             "hosted=%d;refused=%d;owner=%s;attached=%d%d%d%d;enabled=%d%d%d%d;deviceOwner=%d;presentOwner=%d;shadersBlocked=%d;"
             "effects=%d;clipsAllowed=%d;upscaling=%d;packs=%d;hostKeys=%d;settingsVersion=%d;preset=%s;device=%d;capture=%d;"
             "uiScale=%.2f;uiRoom=%.0f;theme=%d",
             modules::hosted() ? 1 : 0, g_refused ? 1 : 0, g_refused ? g_owner.c_str() : (g_claimed ? "modules" : ""),
             g_slots[0].attached, g_slots[1].attached, g_slots[2].attached, g_slots[3].attached, g_slots[0].enabled, g_slots[1].enabled,
             g_slots[2].enabled, g_slots[3].enabled, deviceOwner(), presentOwner(), config.shadersBlocked() ? 1 : 0,
             config.settings.enabled ? 1 : 0, clips::allowed() ? 1 : 0, modules::on(modules::kUpscaling) ? 1 : 0,
             modules::on(modules::kPacks) ? 1 : 0, keys::hostOwned() ? 1 : 0, config.settingsVersionRead(), config.preset.c_str(),
             hook::hasGameDevice() ? 1 : 0, g_captureWanted ? 1 : 0, g_lastUiScale, g_lastUiRoom, g_lastTheme);
    return text;
}

} // namespace hostbridge
} // namespace tmshaders
