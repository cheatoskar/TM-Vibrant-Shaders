// The TMVS menu's pages (src/menu.cpp) in their own window on OpenTMF, with TMVS' widgets (tmvs_ui.h), in TMVS' order.
// What OpenTMF cannot do yet is in the menu too, with a short note under its label.
#pragma once

#include <string>
#include <vector>

#include "horizon_plugin.h"
#include "imgui.h"
#include "packs.h"
#include "tmvs_model.h"

namespace tmvs {

struct MenuContext {
    const HorizonHostApi* h = nullptr; // for the ck widgets
    Config* config = nullptr;
    bool shaderAttached = false;       // the host took a shader_* call
    std::string hostLook, hostLevel;   // shader_get_look (ABI 1.1)
    bool hostAuto = false, hostLookKnown = false;
    std::vector<std::string> luts;     // the LUT choices in the host's order: the pack's, then <data>/luts/*.cube
    std::string menuKey = "F8", effectsKey = "F7", panelKey = "Ctrl+F6";
    std::string saveKey = "F4", lastRunKey = "Ctrl+F4", runSoFarKey = "Ctrl+Shift+F4"; // the clips' keys
    ImTextureID (*picture)(const std::string& preset) = nullptr; // a preset's picture, 0: none
    bool canPicture = false;           // the host takes pictures of the game (capture_view)
    ImTextureID (*icon)(int size) = nullptr;                     // the mod's icon for the header, size pixels
    bool (*open)(const std::string& target) = nullptr;           // a folder or web page; null or false: copied instead
    // The comments of the map open in the editor (false: none open), and putting new ones there. Null: not in this OpenTMF.
    bool (*mapComments)(std::string& comments) = nullptr;
    bool (*setMapComments)(const std::string& comments) = nullptr;
    bool (*modPacks)(std::vector<packs::Pack>& out) = nullptr;   // OpenTMF's own list (get_mod_packs); null: we look ourselves
    std::string userFolder;            // the player's TrackMania folder (Skins, Tracks)
    std::string dataFolder;            // <data>/plugins/data/tmvs-look
    std::string version;
    bool showOverlay = false;          // the menu window (TMVS: config.showOverlay, F8; not saved)
    bool keyboardCaptured = false;     // capture_keyboard holds the keys for the window: Esc closes it
    const char* autoQualityReduced = nullptr; // the effects auto quality turned off, nullptr none
    bool windowsKept = false;          // a page's own window stays on screen with the menu closed
    bool hideWindows = false;          // a hi-res photo's tiles, a video frame: no page window (overlay.cpp:1023)
    int debugView = 0;                 // Studio's Debug view (tmvs.DebugView), not saved (TMVS: settings.debugView)
};

// Works: OpenTMF does it. WaitsHost: bound to a host key this OpenTMF does not have. NeedsHost: no host key or function yet.
// Locked: OpenTMF always has one state (it renders itself), shown with a note.
enum class Support { Works, WaitsHost, NeedsHost, Locked };
Support support(const FieldDef& f);
// Asks once, at the start, which host keys (tmvs.<key>) this OpenTMF has. Null: it cannot say, a fixed list counts.
void askHostKeys(bool (*known)(const char* key));
bool supported(const FieldDef& f); // in OpenTMF's menu at all (menu.cpp supported + the TMNF host's rule)
float lockedValue(const FieldDef& f);
const char* lockedNote(const FieldDef& f);

void drawShadersPage(MenuContext& m);
void drawCustomizePage(MenuContext& m);
void drawStudioPage(MenuContext& m);
void drawMapsPage(MenuContext& m);
void drawPerformancePage(MenuContext& m);
void drawVideoPage(MenuContext& m);
void drawPacksPage(MenuContext& m);
void drawMiscPage(MenuContext& m);
void drawClipsPage(MenuContext& m); // clips_page.cpp
void drawClipToast();               // "Clip saved 0:42.37" in the game, 3 s
void drawSettingsPage(MenuContext& m);
void drawAboutPage(MenuContext& m);

// The menu window over the game (menu.cpp:3395 drawMenu), from draw_overlay. Returns whether it is still open.
bool drawMenuWindow(MenuContext& m);
bool setAuthorsShader(MenuContext& m); // the current look into the comments of the map open in the editor
void detachMenuPage(MenuContext& m, int id); // the page (ui::Page) in a window of its own
// The short entry under Mods: open the window, preset, Intensity, presets per map type, Effects.
void drawModsPage(MenuContext& m);

// Clears the hover preview when no card was under the pointer this frame (called after the pages).
void endMenuFrame(MenuContext& m);

} // namespace tmvs
