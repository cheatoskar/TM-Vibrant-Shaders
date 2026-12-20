#pragma once
#include "imgui.h"
#include <windows.h>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace tmshaders {
struct Field;
struct Settings;
class Config;

// The F8 menu, shared by the TMNF and the ManiaPlanet builds. The game side fills a Host.
namespace menu {

// GPU time per pass, for the Performance page.
struct PassTimings {
    virtual ~PassTimings() = default;
    virtual int count() const = 0;
    virtual const char* name(int pass) const = 0;
    virtual float time(int pass) const = 0; // ms
    virtual float total() const = 0;        // ms
};

// The Resource packs page's packs (TrackMania Nations/United: the environment mods in
// Skins\<Environment>\Mod). The choices themselves are in Config (packChoices).
struct ResourcePacks {
    struct Pack {
        std::string environment; // "Stadium"
        std::string name;        // shown
        std::string file;        // the choice saved for it (UTF-8)
        std::string detail;      // a line about it ("4.0 MB")
        bool usable = true;      // false: the game doesn't know it yet (added after it started)
    };
    virtual ~ResourcePacks() = default;
    virtual const std::vector<Pack>& packs() = 0;
    virtual std::vector<std::string> environments() = 0; // Stadium first
    virtual void refresh() = 0;                           // the folders read again
    // The pack's picture (0: none, or not loaded yet) and its size in pixels.
    virtual ImTextureID preview(size_t index, int& width, int& height) = 0;
    virtual void openFolder(const std::string& environment) = 0;
    virtual std::string status() = 0; // what the last map loaded with ("" before the first)
    virtual bool hooked() = 0;        // false: this game build can't
    // The loaded map: whether its pack can be switched now, and whether the choice differs.
    struct Live {
        bool possible = false, differs = false;
        std::string environment, shown, wanted;
    };
    virtual Live live() = 0;
    virtual std::string applyNow() = 0; // switches the loaded map's textures; a line saying how it went
};

// Horizon Host's look (plugin ABI 1.8 themes) for the pages drawn in its menu. Kind None: an older host or our
// own F8 menu, which keep the menu's own look.
struct Theme {
    enum Kind : int { None = 0, Stadium = 1, Exchange = 2 };
    int kind = None;
    ImVec4 accent{}, accent2{}, accentDeep{}, accentInk{}; // accentInk: text on accentDeep
    ImVec4 text{}, text2{}, muted{}, line{};
    ImVec4 surface{}, surface3{}, field{}, fieldBorder{}, button{}, buttonHover{};
    float radiusSm = 0.0f, radius = 0.0f, radiusPill = 0.0f; // pixels, scaled
    ImFont* fontBody = nullptr;  // null: the current font
    ImFont* fontLabel = nullptr; // labels, values, section headers (Stadium: Barlow Condensed Bold)
    ImFont* fontSmall = nullptr;
    ImFont* fontDisplay = nullptr; // big titles (ABI 1.9; null: the title font)
    ImFont* fontMono = nullptr;    // monospaced digits (Stadium: Consolas, as Horizon's tables; null: none loaded)
    // The game's picture blurred, over the whole display (ABI 1.9 menu_blur, while the player has Blur on): drawn
    // behind the pages under the tint. 0: none, the tint alone. tint: the host's menu_tint (alpha 0: ours).
    ImTextureID blur = 0;
    ImVec4 tint{};
};

// The F8 menu's own themes (Config::menuTheme; the numbers of Horizon's HORIZON_THEME_*).
enum : int { kThemeStadium = 0, kThemeExchange = 1, kThemeClassic = 2 };
// The game, for Exchange's colour (as on the Exchange website).
enum class GameColour { Nations, United, Eswc, Sunrise, Original };
// The game's colour for its engine::gameName() ("TrackMania United Forever", "...ESWC", ...).
GameColour gameColourOf(const char* gameName);
// The F8 menu's look for a theme: Horizon's colours with the menu's own fonts (Barlow embedded, Segoe UI).
// Classic: kind None. After setupStyle.
Theme ownTheme(int choice, GameColour game);

struct Host {
    // Horizon Host's theme for its menu's pages, or the F8 menu's own (kind None: the menu's own look).
    Theme theme;
    // The Settings page offers the F8 menu's theme (Config::menuTheme; false: this game's menu has none).
    bool themeChoice = false;
    // Stadium's round page tabs: asks the host to show page `id` in its menu (true: it does, the next draw
    // is that page's). Null or false: the tabs switch the page inside the host's current one.
    std::function<bool(int)> selectPage;
    // The Resource packs page (null: no such page, TrackMania 2).
    ResourcePacks* resourcePacks = nullptr;
    // The Misc page: minimap, split times, finish effects (null: no such page, a build without
    // TMVS_MISC_TOOLS). Draws the page's content.
    std::function<void()> miscPage;
    // ... with the minimap (false: TrackMania 2, whose Misc page has only the split times, the
    // Session panel and the finish effects; its tab says so).
    bool miscMinimap = true;
    // The instant replay clips (src/clips), the Clips page (null: no such page, TrackMania 2): its
    // recording settings, and its saving (keys, the last runs, the last clips).
    std::function<void()> clipsPanel;
    std::function<void()> clipsSaving;
    // 100 Hz replay copies (src/smoothcopy.h; null: not in this game): start one, whether one runs,
    // the last result line, whether the tool is there.
    std::function<void()> smoothCopyStart;
    std::function<bool()> smoothCopyBusy;
    std::function<std::string()> smoothCopyStatus;
    std::function<bool()> smoothCopyTool;
    // The VR mod (TrackMania Forever OpenXR): 0 not running, 1 running with only the menu in the
    // headset, 2 with the effects in both eyes. Null: this game has none.
    std::function<int()> vrState;
    bool depthAvailable = true;
    bool engineHooks = true;
    bool sunKnown = false;
    float sunDirection[3] = {};
    const char* shaderError = nullptr;
    const PassTimings* timings = nullptr;
    // The picture of a preset (0 = none).
    std::function<ImTextureID(const std::string&)> picture;
    // The mod's icon for the header, as a square texture of that many pixels (0 = none).
    std::function<ImTextureID(int)> icon;
    // What auto quality turned off right now (null: nothing, or no auto quality in this game).
    std::function<const char*()> autoQualityReduced;
    // The open map's shadows are still those of the other time of day (its lightmap was baked at load
    // with or without real night, and the look switched since): a short line for the player, null none.
    std::function<const char*()> mapLightNote;
    // The comments of the map open in the editor (Author's Shader).
    std::function<bool(std::string&)> mapComments;
    std::function<bool(const std::string&)> setMapComments;
    // Photo mode: the f-number of an aperture setting.
    std::function<float(float)> fNumber;
    // Photo mode's compare split (null: none): on/off, line position, game's image on the right,
    // and turning photo mode on when the split is switched on.
    bool* splitOn = nullptr;
    float* splitPosition = nullptr;
    bool* splitSwapped = nullptr;
    // What the other side shows: "" the game's image, else a preset (null: only the game's image).
    std::string* splitPreset = nullptr;
    // The compare split switch's second line: what photos and the game's side get (null: TMNF's).
    const char* splitNote = nullptr;
    std::function<void()> photoOn;
    // TrackMania Nations/United: photo mode can leave the cars out (the *Hide car* switch).
    bool photoHideCar = false;
    // ... and its replay editor's panels (the *Hide editor* switch; false: TM Nations ESWC and
    // TrackMania 2, whose replay editor the mod doesn't hide).
    bool photoHideEditor = true;
    // Photo mode can start by itself with the game's free camera (the *Auto photo mode* switch;
    // false: TM Nations ESWC and TrackMania 2, where that camera isn't hooked).
    bool photoAutoMode = false;
    // Photo mode can hide the game's HUD (the *Hide HUD* switch; false: TM Nations ESWC, no hook on
    // its interface).
    bool photoHideHud = true;
    // A photo, a capture or the video export is running: no detached windows this frame.
    bool hideDetached = false;
    // Horizon Host (TM Horizon's in-game menu) runs: the Menu panel shows the switch that hides this
    // menu while Horizon's is open.
    bool horizon = false;
    // The settings this game can do (null: all); the others are not shown.
    std::function<bool(const Field&)> supports;
    // Whether shaders can be reloaded (TMNF only). The hotkeys themselves are in keys.h.
    bool reloadShaders = true;
    // The debug views (value of Settings::debugView, name); empty: TMNF's list.
    std::vector<std::pair<int, const char*>> debugViews;
    // This game's own tooltips (key, text), ahead of the shared ones: settings that work
    // differently there (ManiaPlanet's real night, its moon, replays it can't tell from driving).
    std::vector<std::pair<const char*, const char*>> tips;
    // This game's own widget for Game moonlight (EngineMoon), with the menu's label; returns
    // whether it changed (null: TMNF's three choices). TrackMania 2 can't move its moon.
    std::function<bool(Settings&, const char*)> engineMoon;
    // The game's own options, a panel first on the Settings page (null: none).
    const char* gamePanelTitle = nullptr;
    std::function<void()> gamePanel;
    // Horizon Host (plugin ABI 1.4, ui_metrics): its UI scale (screen height / 1080 times the player's
    // content scale) and the width of the container the page is drawn in right now (the menu page, a
    // popped-out panel or a free plugin window). 0: not given (our own menu, an older host).
    float uiScale = 0.0f;
    float uiRoom = 0.0f;
};

// Colours, sizes and fonts (after ImGui::CreateContext, before the renderer backend).
void setupStyle(HWND window);
float scale();
ImFont* titleFont(); // headings (null before setupStyle)
// A look setting was changed outside the menu's pages (the photo panel's sliders): the preset becomes Custom
// (or the base preset again when everything is back), as for the menu's own sliders; without it a
// map-type preset or a mood change puts the preset's values back over the change.
void lookEdited(Config& config, Settings& s);
// The menu's windows: the menu itself when it is open, and the pages the player pulled out of it
// into windows of their own (those with "Keep open when the menu closes" also while it is closed).
// Host::hideDetached: a photo or a capture is being taken, no detached windows.
void draw(const Host& host);
// Page ids (menu.cpp's Page enum), and the pages only Horizon's menu shows (TMVS 2.0 as Horizon modules).
namespace pages {
enum : int {
    kShaders = 0, kCustomize = 1, kStudio = 2, kMaps = 3, kPerformance = 4, kSettings = 5, kAbout = 6, kVideo = 7, kPacks = 8,
    kMisc = 9, kClips = 10,
    kCaptureSettings = 100, // photo mode and the folders (the Capture module's Settings tab)
    kUpscaling = 101        // Render scale and FSR (the Upscaling module's Settings tab)
};
} // namespace pages
// One page's body (Page ids as in menu.cpp: 4 Performance, 5 Settings, ...) inside a window someone else
// made: Horizon Host's panel (src/horizonplugin.cpp). False: no such page in this game.
bool drawPageForHost(int id, const Host& host, ImFont* titleFont = nullptr);
// A page drawn for the host stopped in the middle (the host's crash guard caught an exception in it):
// what drawPageForHost changed for the draw is put back. Nothing when no such draw runs.
void abortHostDraw();
// A detached window wants to stay on screen with the menu closed: the host must keep calling draw
// and let the mouse reach it the way it does for the compare split's bar.
bool pinnedWindows();
// A setting's explanation for its tooltip (null: none), for the host's own panel too.
const char* tooltip(const char* key);
// Set when the user asks for a shader reload from the menu; cleared by the call.
bool consumeReloadRequest();
// Photo mode's compare split, at its line near the bottom of the screen: `mine` (your look's
// name) on its side, the other side (`other`: "" = the game's image, else a preset) as a list to
// switch it without the menu. `note`: a line above the list (empty: none); `bottom`: the bar's
// distance from the bottom of the screen (pixels at scale 1). Between NewFrame and Render.
void drawSplitBar(const std::string& mine, std::string& other, float position, bool mineLeft, const std::string& note,
                  float bottom = 24.0f);

} // namespace menu
} // namespace tmshaders
