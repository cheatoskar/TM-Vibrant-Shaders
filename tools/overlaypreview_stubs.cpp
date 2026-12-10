// What the Misc page's overlay windows (src/misc: split times, Session panel, minimap) need from the game, stood in for
// by nothing: the tools/menupreview.cpp --overlay scene draws them offscreen with a made-up race and map
// (splits::previewState, mapview::previewPicture). Development tool only; never part of the mod.
#include "engine.h"
#include "photo.h"
#include "misc/internal.h"

namespace tmshaders {
namespace engine {
namespace {
int g_map = 0;
} // namespace
bool legacy() { return false; }
bool eswc() { return false; }
const char* legacyName() { return ""; }
const char* gameName() { return "Nations Forever"; }
bool replayEditorOpen() { return true; }
bool editorOpen() { return true; }
bool mapOpen() { return true; }
void legacyDrawHooks(bool) {}
bool legacyReplayShown() { return false; }
bool stadium() { return true; }
bool carPose(CarPose& pose) {
    // Near the road's corner at the left of the made-up map (cell 3, 3: world 96 m).
    pose.position[0] = 96.0f + 80.0f;
    pose.position[2] = 112.0f;
    pose.forward[0] = 1.0f;
    pose.forward[2] = 0.0f;
    return true;
}
const void* currentMap() { return &g_map; }
std::string idText(const void*) { return std::string(); }
std::string currentMapUid() { return "preview"; }
bool legacyMapBlockList(uint32_t&, uintptr_t&) { return false; }
bool legacyMapBlocks(LegacyMapBlocks&) { return false; }
bool legacyReplayCarPose(CarPose&) { return false; }
RaceKind raceKind() { return RaceKind::Solo; }
int respawns() { return 0; }
bool raceTimes(RaceTimes&) { return false; }
bool raceGhostTimes(std::vector<int>&, int&) { return false; }
bool carSpeed(float&) { return false; }
} // namespace engine

namespace photo {
bool viewArea(UINT, UINT, RECT&) { return false; }
} // namespace photo

namespace hostbridge {
int hostThemeChoice() { return -1; }
} // namespace hostbridge

namespace misc {
namespace topview {
void setWanted(bool) {}
void onDraw(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT, const float[16], const float[16]) {}
void releaseDevice() {}
void precompile() {}
void setRegion(uint64_t, float, float, float, float, float, int, int) {}
void clearRegion() {}
void render(IDirect3DDevice9*) {}
IDirect3DTexture9* picture() { return nullptr; }
int meshes() { return 0; }
void noteFrame(double) {}
} // namespace topview
namespace blockmesh {
bool firstPassDone() { return true; }
bool available() { return false; }
void read(IDirect3DDevice9*, uint32_t, uintptr_t, float) {}
} // namespace blockmesh
namespace confetti {
void start(bool, bool) {}
void draw(const Frame&) {}
bool active() { return false; }
} // namespace confetti
namespace tmx {
std::wstring cached(const std::string&) { return std::wstring(); }
bool knownMissing(const std::string&) { return false; }
void want(const std::string&) {}
Status status() { return Status(); }
} // namespace tmx
} // namespace misc
} // namespace tmshaders
