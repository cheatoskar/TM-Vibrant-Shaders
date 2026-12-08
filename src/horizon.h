#pragma once
#include <cstdint>

struct IDirect3DDevice9;
struct IDirect3DSurface9;

// Horizon Host (TM Horizon's in-game mod menu: horizon\host.dll from its dinput8 loader, or the
// ModLoader product's HorizonHost.dll) draws its menu and bar in its own hook of the device's Present.
// Its hook sits in front of ours, so whatever reads the back buffer at our Present finds Horizon's
// interface on it, and our menu is drawn over Horizon's. The host exports three plain C functions
// for mods that are not its plugins (horizon-host docs/plugin-abi.md, "For mods that are not
// plugins"):
//   uint32_t HorizonHost_GetUiState(void)     1 menu open, 2 bar visible, 4 a detached panel (0 while
//                                             a capture is active)
//   void HorizonHost_SetCaptureActive(int)    non-zero: the host draws nothing and takes no input; it
//                                             ends by itself 10 s after the last call
//   uint32_t HorizonHost_Version(void)        (major << 16) | (minor << 8) | patch
// An older host without them, or no host: nothing here does anything.
//
// The game's thread only (the Present).
namespace tmshaders {
namespace horizon {

constexpr uint32_t kMenuOpen = 1u, kBarVisible = 2u, kPanelVisible = 4u;

// Once a frame: looks for the host every few seconds until it is found (it may load after us);
// logged once with its version. now: GetTickCount().
void tick(uint32_t now);
bool found();
uint32_t version();
// What of Horizon is on screen this frame (0: nothing, or no host).
uint32_t uiState();
bool menuOpen();

// Once a frame (the end of our Present): whether one of our captures reads the whole back buffer at a
// Present to come, where Horizon's interface would be on it. While true the host is told every frame
// to draw nothing; once false it is told once to draw again.
void capture(bool active);
bool capturing();
// Once a frame: TMVS photo mode (F6) on or off. The host hides every widget, panel, its bar and toasts while it is on
// (its menu still opens): as a module the host flag HORIZON_HOST_FLAG_PHOTO (with the capture flag, so older hosts hide
// what they hid before), next to the host its export HorizonHost_SetPhotoMode (host 0.3.4; every frame while on, off
// once). An older host without either: its widgets stay, as before.
void photoMode(bool on);
bool photoModeOn();
// Shutdown: a capture still on ends.
void release();

// Horizon widgets in videos and photos (host ABI 1.13, export HorizonHost_DrawVideoWidgets): the widgets the player chose
// ("Show in videos" / "Show in photos") drawn by the host into `target` (a render target), into its rect x, y, w, h (the
// part the picture shows), laid out as on screen at the picture's height. Our captures read before the host draws at the
// Present, so without this no widget is ever in them. kind: kVideoFrame (timeMs: the video's clock) or kPhoto (timeMs -1).
// Standalone next to the host and as its modules alike (the export is looked up in its module). Returns the widgets drawn,
// 0 none chosen, -1 no host with it or nothing possible now. Logged once per kind. Call it inside a hook::InternalScope.
constexpr int kVideoFrame = 1, kPhoto = 2;
int drawWidgets(IDirect3DDevice9* device, IDirect3DSurface9* target, int x, int y, int w, int h, int kind, int timeMs);
// A part of a larger picture (a hi-res photo's tile; host 0.4.3 export HorizonHost_DrawVideoWidgetsPart): the widgets laid
// out on a picture w x h whose top left corner is at x, y of `target` (outside it too); only what falls on it is drawn.
int drawWidgetsPart(IDirect3DDevice9* device, IDirect3DSurface9* target, int x, int y, int w, int h, int kind, int timeMs);

// TMVS 2.0 as Horizon modules (src/modules/hostbridge.cpp): the plugin API instead of the exports above.
// uiState: what of Horizon is on screen (kMenuOpen ...); capture: the plugin capture flag
// (HORIZON_HOST_FLAG_CAPTURE: hides only its bar and the windows set to hide in photos and videos).
void useHosted(uint32_t (*uiState)(), void (*capture)(bool active), uint32_t version);
void useHostedPhoto(void (*photo)(bool on));

// Tests: how often the host was searched for, and the clock between searches.
int searches();
constexpr uint32_t kSearchEveryMs = 3000;

} // namespace horizon
} // namespace tmshaders
