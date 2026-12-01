#pragma once
#include <d3d9.h>

struct ImFont;

namespace tmshaders {
class Pipeline;
class AutoQuality;
namespace menu {
struct Theme;
}

namespace overlay {

struct Status {
    bool depthAvailable = false;
    bool engineHooks = false;
    bool sunKnown = false;
    float sunDirection[3] = {};
    const char* shaderError = nullptr;
    const Pipeline* pipeline = nullptr;       // GPU time per pass (measured while the menu is open)
    const AutoQuality* autoQuality = nullptr;
    bool hideTools = false; // the Misc page's windows and the menus' status line stay away: the video
                            // export, photo mode, a frame capture or screenshot
    // The F8 menu's glass in the Stadium theme: the back buffer blurred (Pipeline::menuBackdrop); null: the tint alone.
    IDirect3DTexture9* (*menuBackdrop)(IDirect3DDevice9* device) = nullptr;
};

// Gives back the shared mouse property (TMMods.MouseOwner) if it is ours.
void shutdown();
void preReset();
void postReset();
void setStatus(const Status& status);
// Draws the menu (F8) after the game's HUD. Must be called from Present.
void draw(IDirect3DDevice9* device);
// Another mod (the VR mod) owning the menu's render target: it is asked to set the target up
// (pass 0 = headset interface layer, 1 = desktop mirror) just before the menu's draw data is
// rendered, and to put things back after. A prepare returning 0 skips that pass.
struct ExternalTarget {
    int (*prepare)(void* user, int pass) = nullptr;
    void (*finish)(void* user, int pass) = nullptr;
    void* user = nullptr;
    bool drew = false;
};
void setExternal(ExternalTarget* target); // nullptr: the menu draws itself into the current target
bool externalActive();                    // an outside caller has been drawing the menu
bool takeExternalFrame();                 // it drew the menu since the last call (once a frame, at Present)
void pollHotkeys();                       // the hotkeys alone, for a frame the outside caller left out
// One page of the menu drawn into the current ImGui window (Horizon Host's panel, src/horizonplugin.cpp;
// the caller made the host's ImGui context current). False: not ready yet or no such page.
// Called with our own ImGui context current, before the host's is made current for drawPageForHorizon:
// false while the pages can't be drawn (no device yet, our fonts not built).
bool readyForHorizon();
// titleFont: the host's title font (HorizonStyle::font_title), null: its current font. uiScale, room:
// Horizon's UI scale and the width of the container the page is drawn in (plugin ABI 1.4 ui_metrics;
// 0: not given, our own scale and the content region). theme: the host's look (ABI 1.8; null: ours).
// selectPage: shows another of our pages in the host's menu (ABI 1.9 select_panel; null: none, Stadium's tabs
// switch the page inside the host's tab).
bool drawPageForHorizon(int page, ImFont* titleFont = nullptr, float uiScale = 0.0f, float room = 0.0f, const menu::Theme* theme = nullptr,
                        bool (*selectPage)(int) = nullptr);
// The host's crash guard stopped a page in the middle: the menu's state for that draw is put back.
void abortPageForHorizon();
// TMVS as Horizon modules: TMVS's own full menu over the game (its hotkey in the host's table, the button on
// the module's page), opened or closed. While it is open it takes the mouse and keyboard as the standalone
// menu does; its close button or Esc gives them back to the host. `why` for the log.
void toggleHostedMenu(const char* why);
bool hostedMenuOpen();
// Set when the user asks for a shader reload from the menu; cleared by the caller.
bool consumeReloadRequest();

} // namespace overlay
} // namespace tmshaders
