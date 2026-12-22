#pragma once
#include <d3d9.h>
#include <cstdint>
#include <string>
#include <vector>
#include "misc/meshread.h"

// Hooks into the TrackMania Forever "Vision" engine (CVisionViewportDx9).
//
// Addresses come from TmForever.map (build 2011-01-28, identical code in the
// TMLoader 2.12.0 executable). Every slot is verified against the expected
// function address before patching, so an unknown executable simply leaves
// the engine untouched and the plugin falls back to Present-time rendering.
namespace tmshaders {
namespace engine {

// A tick stamp that is never 0 (0 means none) and never ahead of GetTickCount(): `GetTickCount() | 1` was 1 ms
// ahead on an even tick, and `GetTickCount() - stamp` then wrapped to 4294967295 for a whole tick (about 16 ms),
// so a race read a frame ago looked older than 1 s or 5 s (the split panel flickered on ESWC and Original, my
// test 2026-12-09: switched 488 times in a minute of driving).
inline DWORD tickStamp() {
    const DWORD now = GetTickCount();
    return now ? now : 1;
}

struct Matrix4 {
    float m[4][4];
};

// Camera data captured for the camera currently being rendered.
struct CameraInfo {
    void* camera = nullptr;
    Matrix4 view{};        // world -> view, row-vector convention (D3D)
    Matrix4 projection{};  // view -> clip, row-vector convention (D3D)
    float location[12]{};  // raw GmIso4 the engine passed (3x3 rotation + translation)
    bool hasView = false;
    bool hasProjection = false;
};

struct Callbacks {
    void (*frameBegin)() = nullptr;
    void (*cameraBegin)(void* camera) = nullptr;
    void (*cameraEnd)(void* camera, const CameraInfo& info) = nullptr;
    void (*overlayBegin)() = nullptr;
    void (*overlayEnd)() = nullptr;
    void (*frameEnd)() = nullptr;
};

bool install(const Callbacks& callbacks);

// The game's Cpu/Gpu synchro (CSystemConfigDisplay::GpuSync, the launcher's "Cpu/Gpu synchro") as its
// viewport runs it (CVisionViewportDx9::SyncGpuInit: a ring of event queries, one issued after each
// Present, docs/performance.md "Cpu/Gpu synchro"): after frame N the game waits until the GPU has
// finished frame N - frames. half: that wait sits at the next frame's start (RenderFrameBegin) instead
// of right after Present. "Immediate" (the default) is frames 0, half false: the CPU waits for the frame
// it just sent, so nothing of the GPU's work overlaps the game's next frame on the CPU.
struct GpuSync {
    bool known = false; // read from the viewport (every supported game, once a frame ran)
    bool none = false;  // "None": no wait
    int frames = 0;
    bool half = false;
};
GpuSync gpuSync();
// Its name as the launcher shows it ("Immediate", "1 Frame & Half", "None"; "?" not known).
const char* gpuSyncName(const GpuSync& sync);
// Overrides the game's shadow quality (-1 = keep the game's setting).
void forceShadows(int mode);
bool active();
// The game's Direct3D device as its viewport (CVisionViewportDx9) holds it, read in the frame that
// runs now (TrackMania Nations/United Forever; null elsewhere or before the first frame). For a
// device whose creation our CreateDevice hook never saw.
void* viewportDevice();
// The game runs on the 2006 engine (src/legacygames.h: TrackMania Nations ESWC of the unofficial 1.80
// patch, TrackMania Sunrise of the Windows 10 repack, TrackMania Original of the Online Patch v2, each
// told by its exe's SHA-256): the viewport's frame and camera hooks, the view, the projection and the
// keyboard read; map loads (SetChallenge), the race's local car (position, axes, speed), its starts,
// respawns and checkpoint times, the replay editor and Hide car read from the game's objects once a
// frame (engine.cpp's LegacyEngine per game); the replay's "Shoot video" read from its shooter and the
// viewport's flags (videoExport, no file hooks: the game writes its own AVI). The materials only with
// LegacyMaterials (legacyMaterials below); nothing of the clip player.
bool legacy();
// Of those, TrackMania Nations ESWC (Stadium only, its maps' identifiers "eswc-...").
bool eswc();
// Which of them: legacy::Game's value (0 ESWC, 1 Sunrise, 2 Original), -1 not one of them.
int legacyGame();
// What the 2006 engine's hooks found in this exe (the menu shows a setting only where it does something).
struct LegacyFeatures {
    bool viewDistance = false; // CHmsCamera::ZClipCompute hooked (ViewDistance)
    bool blockDetail = false;  // CPlugTreeVisualMip::s_ScaleZ found (BlockDetail)
    bool grassReach = false;   // the grass mips' level choice found (GrassReach; ESWC)
    bool gameFx = false;       // the game's bloom / colour FX CanActive patched (DisableGameFX)
    bool freeCam = false;      // the free camera's switch hooked (auto photo mode)
};
LegacyFeatures legacyFeatures();
// "TrackMania Sunrise" ("" not one of them), for the log and the menu.
const char* legacyName();
// The game: legacyName(), else the Forever build ("Nations Forever", "United Forever"; "" before install).
const char* gameName();
// The exe is one of those games but not the supported build (or its engine isn't where expected):
// the mod stays off (plugin.cpp), `why` says so for the log.
bool exeRefused(const char** why = nullptr);
// The log's file name for one of those games by the exe's name (before any hook is checked):
// "tmvs-eswc.log", "tmvs-sunrise.log", "tmvs-original.log"; null for every other game.
const wchar_t* legacyLogName();
// The 2006 engine: where the race's local car is drawn, also while the race is paused or before its
// clock runs (carLocation answers only while it runs). False: no race or no car.
bool legacyCarPosition(float position[3]);

// Camera info of the camera currently between RenderCameraBegin/End (or the last one).
const CameraInfo& currentCamera();

// True while a MediaTracker clip plays (replays, intros, the replay editor) or the video
// export runs: the moments for motion blur and depth of field. False while driving.
bool cinematicActive();
// True while only the clip player runs (no clip viewer's cameras, no video export) and a race
// checks its player every frame: a clip of the map (its in-game triggers: a camera in a loop,
// texts at the start) plays while the player drives. cinematicActive() is true then too.
bool clipInRace();

// Sub-pixel offset (NDC) added to every perspective projection the engine computes from now
// on, for TAA: each frame samples the pixels at a slightly different spot. 0, 0 = off.
void setProjectionJitter(float x, float y);

// Hi-res photos: every perspective projection zooms in on one tile of the view
// (NDC x' = scaleX x + offsetX, y likewise). 1, 1, 0, 0 = off.
void setProjectionTile(float scaleX, float scaleY, float offsetX, float offsetY);

// The camera (CHmsCamera) the plugin shades: zoom and tiles apply to its projection only.
void setMainCamera(const void* camera);

// Accumulation depth of field: moves the main camera's eye by (x, y) metres in view space and shears
// the projection so the plane at focusDistance metres (view-space z, the depth the shaders use)
// stays put. Applied to every main camera projection until cleared (0, 0), after zoom, tiles and
// jitter. The engine computes a camera's projection BEFORE its RenderCameraBegin (both for the
// screen and for the export's samples rendered into textures), so a change made in the
// cameraBegin callback only reaches the next render: set it in frameBegin, or use the table below.
// cameraMatrices() and the SetTransform the plugin sees carry the offset matrix.
void setLensOffset(float x, float y, float focusDistance);
// The same with a table of offsets (count pairs x, y; at most 128): while the game supersamples
// the main camera (the video export's "high quality", sub-frames of its motion blur included)
// the render of its sample k (0 .. n n - 1 within one video frame, the game's own order) gets entry
// k % count; other main camera renders take the entries in turn from the call on. count 0 = off.
// One call before the export's first stepped frame is enough; calling it again restarts the turn.
void setLensSamples(const float* xy, int count, float focusDistance);
// The main camera's last projection (computed just before its RenderCameraBegin, so in the
// cameraBegin callback: the render that begins): the game's supersampling sample it was for
// (index 0 .. count - 1 within its video frame; false and -1 when the game didn't supersample it)
// and the lens table entry it got (-1 none).
bool mainCameraSample(int& index, int& count, int& lensEntry);

// The view and projection (D3D layout, as SetTransform gets them) the engine computed for the
// camera that began last, before its RenderCameraBegin. False when it computed none.
bool cameraMatrices(float view[16], float projection[16]);

// Photo mode zoom: every perspective projection magnified about the centre (1 = off; only
// in, never out, since the engine culls with its own field of view).
void setProjectionZoom(float zoom);

// Hides the race / replay interface (HUD) while true: the photo mode. Through the game's own
// switch (CGamePlaygroundInterface), so menus and the 3D view are drawn as always.
// Photo mode's Hide car: the game's draws of the cars (not their smoke or tyre marks) are skipped.
void hideCars(bool hide);
// Hide car is on / the game is inside a car's own colour draw (the device hook skips it and learns
// its vertex buffer, so the passes that draw the same mesh under other shaders are found).
bool hidingCars();
bool carDrawNow();
// Photo mode's Hide editor: the replay editor's (MediaTracker's) panels stay hidden, by the game's own
// interface switch (its Tab key), and its 3D view fills the screen; back with photo mode. Without the hook or
// an open editor nothing happens.
void hideEditor(bool hide);
// The replay editor (MediaTracker) is open: the app's editor is one (read only).
bool replayEditorOpen();
// Any editor is open (the app's editor slot holds one: the map editor, the replay editor, ...; on a server Horizon
// Host sees one there all session). Not readable: true.
bool editorOpen();
void hideOverlay(bool hide);

// Skips the game's own FX post-processing (bloom and colour filter, the launcher's "FX"
// option) while true: it worked on the same image as the mod (glow twice, smeared).
// The game's setting itself is not touched. The engine asks only when it starts its
// effects (map load), so a change shows from the next map on.
void skipGameFx(bool skip);

// No adaptive view distance (the launcher's "ZClip" cuts the far blocks when the frame rate
// drops) while true: the photo mode wants the whole map.
void fullViewDistance(bool full);
// ViewDistance: the main camera draws nothing beyond `metres` (0: as far as the game does). The
// game's own cut (ZClip) with a fixed distance: the render frustum's far plane, which its zones are
// culled against, so far blocks are not drawn at all. fullViewDistance wins (photo mode).
void viewDistanceLimit(float metres);
// BlockDetail: 0 the game's own block meshes, 1/2/3 the smooth (high) mesh levels to 1.5x/2x/4x the distance
// (road blocks twice that: their distance halved in SetQualityFromMinZ), 4 always
// the smooth ones. The game's global mesh distance scale (CPlugTreeVisualMip::s_ScaleZ), written each
// frame while 1 or 2 (the game sets it again when its display settings are applied); back to the game's
// value at 0. Visual only: the physics never reads it. TMNF and TMUF only.
void blockDetail(int level);
// The mod unloads: the block meshes' distance scale back to the game's (nothing when BlockDetail never wrote it).
void restoreBlockDetail();
// GrassReach: 0 the game's detail grass (the blades around the camera), 1/2/3 to 1.5x/2x/3x its distance. The
// grass mips' own far distances (CPlugTreeVisualMip::LevelsFarZ, which the level choice and the fence shader
// both read), multiplied when each is next drawn; Game puts the game's values back the same way. Called each
// frame. Visual only. TMNF, TMUF and Nations ESWC.
void grassReach(int level);
// The mod unloads: the game's far distances back on every grass mip still holding ours.
void restoreGrassReach();

// The game's material (CPlugShader) of the draw call being made, null between draws and
// without the hooks. A first step towards per-material masks (lamps, glass, water).
const void* currentShader();
// The draw being made is a car's own material (a Vehicles shader: body, glass, lights; not smoke or wheel marks).
bool isVehicleDraw();
// The scene item (CHmsItem) of the player's car in the race that runs now (CGamePlayer +0x28 -> CGameMobil +0x14 ->
// CSceneMobil +0x28), 0 without one. A draw whose currentItem() is this is the player's car.
uintptr_t playerCarItem();
// The menu or photo mode used this Esc press: the game doesn't see it (it would pause) until
// the key is released.
void swallowEscape();
bool escapeSwallowed();
// While a TMVS text field (or the menu's key capture) has the keyboard, the game reads no key at all:
// it reads the keyboard itself (DirectInput, CInputPortDx8::DeviceReadHardwareCurState), so keeping the
// window messages from it was not enough (Backspace in the search box respawned the car). `ours`: our own
// menu, set every frame; hostTyping: Horizon's menu has a text field focused while it draws our page
// (it holds for 250 ms, the page is drawn every frame while it shows).
void blockGameKeyboard(bool ours);
void hostTyping();

// A night sky replaces the sun: the game's halo around its sun (a lens flare drawn over the
// geometry in front of the sun) fades out.
void hideSunFlare(bool hide);
// A night sky replaces the game's: the environment's painted horizon (Island's sunset ring) isn't drawn.
void hideGameSky(bool hide);
// The look draws its own sky or clouds: the game's cloud sprites (Stadium) aren't drawn.
void hideGameClouds(bool hide);
// Real night under night skies: at each map load `decide` gets the map's time of day (0..1,
// night outside (0.25, 0.75]) and answers whether the game lights the map at midnight
// instead (its own moon, fog and sky; no baked sun). Visual only: the map stays as it is.
void setNightAtLoad(bool (*decide)(float dayTime));
// The game's moon on night maps under the black hole (EngineMoon). At each map load, before the
// scene is made, `decide` gets the map's time of day and whether it is lit at midnight, and
// answers what the game's moon does there: mode 1 shines from `toward` (world direction towards
// the light: the lightmap baked at load, the glints, the car), 2 off (ambient and lamps stay).
// Fixed for the map: its lightmap is baked once.
struct MoonLight {
    int mode = 0;
    float toward[3] = {0.0f, 1.0f, 0.0f};
};
void setMoonAtLoad(bool (*decide)(float dayTime, bool litAtNight, MoonLight& moon));
// The moon of this map is changed and the game's weather has used it.
bool moonReplaced();
// The loaded map's own time of day (-1 unknown) and whether it is lit at midnight instead.
float mapDayTime();
bool mapLitAtNight();
// Real night switched on or off while a map runs: the weather jumps to midnight or back to the
// map's time (only call it in gameplay: the weather of a map that was left may be gone).
bool relightNight(bool night);
// The map's lightmap no longer fits its light: it was baked at load at midnight (night sky) and real
// night is off now, or the other way round. The lightmap's sun mask is the shadow of the light that
// shone at the bake (the moon from the side, the black hole, or the map's sun), so the sun of the
// other time falls on the wrong shadows until the map is loaded again. False with a lightmap from
// the game's cache (the map's own day bake) and without a map.
bool lightmapStale();
// Real night kept: when the weather's clock left the forced midnight (an end-of-race replay may
// set it itself, the sun came back), it is logged and, with `fix`, jumped back. Once a frame in
// gameplay, before the scene is drawn. True when it jumped.
bool keepNight(bool fix);
// The game's lens flares since the last call (for the log): other lights, the sun, the sun's hidden.
void flareCounts(unsigned& other, unsigned& sun, unsigned& hidden);
// What the material being drawn is (from its shader file; Neon: from its textures, the neon
// strips of Stadium's road borders and curbs; Dirt: the terrain's Soil shaders), Other between
// draws. Seven at most: the class takes the stencil's low three bits.
enum class Material : unsigned char { Other = 0, Light = 1, Car = 2, Glass = 3, Grass = 4, Water = 5, Neon = 6, Dirt = 7 };
Material currentMaterial();
// The class and shader file of a material (currentShader; false: no name). For F12's
// material ids (capture_NNN.mat).
Material materialClass(const void* shader);
// How the minimap's Real look draws a material from above. The older games: the ground's class from the
// material table (independent of LegacyMaterials), whether its colour texture is projected (the shader's name
// has "PDiff": its texture coordinates come from the world position, not the mesh's, so the mesh's own would
// sample one spot of it) and whether it is a cut-out (grass blades, "Fence": alpha tested). Forever: the
// material's class alone.
struct MinimapLook {
    enum Ground : unsigned char { None = 0, Grass, Dirt, Sand, Snow, Rock, Water };
    Ground ground = None;
    bool projected = false;
    bool cutout = false;
    const char* className = "";   // the table's class name ("" none), for the log
};
MinimapLook minimapLook(const void* shader);
// A booster pad: Stadium's turbo pads and the cycling TurboRoulette, decals the game draws over
// the road that light themselves (the shader's or one of its textures' file names has "Turbo"
// in it). Forever only; one look per material and map. currentSelfLit: the material being drawn.
bool selfLitDecal(const void* shader);
bool currentSelfLit();
// See-through scenery glass (selflit::isSceneryGlass): the roof panels, the control tower's windows. Forever only.
bool currentSceneryGlass();
bool materialFile(const void* shader, wchar_t* out, size_t size);
// Its textures' files, "; " between them (false: none read).
bool materialTextures(const void* shader, wchar_t* out, size_t size);
// Its colour map: the Direct3D texture the game binds for it (null: none known or not loaded),
// with the file's name in `file` (the Real look picture of the minimap).
IDirect3DBaseTexture9* materialDiffuse(const void* shader, wchar_t* file, size_t size);
// Where the game keeps the Direct3D texture of a material's texture whose file name holds `name`
// (case-insensitive): its CDx9TextureKeeper's texture slot (+0xc), the one the game binds and draws
// into. Null when none, the keeper isn't made, or it keeps a system-memory copy (+0x8: the game
// would upload that copy into the slot's texture). Forever only. SharpWaterMirror swaps the
// sea's mirror texture there (plugin.cpp).
IDirect3DBaseTexture9** materialTextureSlot(const void* shader, const wchar_t* name);
// Where the minimap's block reading (misc/blockmesh.cpp, misc/meshread.h) finds a block's meshes in
// this game: the members' offsets and the game's code addresses (rebased to this process) it compares
// its reads against, never called (a mesh tree's class by its vtable's child functions, a visual's
// geometry kind by its keeper's loader). Forever and the three 2006 engine games (meshread.h:
// foreverLayout, eswcLayout, sunriseLayout); false on an unknown build.
bool meshLayout(misc::meshread::Layout& out);
// The 2006 engine: a CConstructionBlock's name (its info's file name without the extension), for the log.
std::string legacyBlockName(uintptr_t block);
// The draws' materials are known and their textures can be read: the neon strips are told by
// their material (Material::Neon), not by their colour. False on an unknown build, without the
// draw hooks, or while no texture had a file name yet.
bool neonMaterialsKnown();
// Development: log each material once with its file (tmvs.log "shader ...").
void shaderCensus(bool on);
// The 2006 engine (ESWC, Sunrise, Original), set before install from dev.ini: LegacyCensus logs each
// shader, its textures and the map object once per map (tmvs-<game>.log "census: ..."). It only takes
// effect when install recognises one of these games (the dev.ini is shared with Forever's TMVS).
void legacyCensus(bool on);
// LegacyMaterials (settings), once a frame: on the 2006 engine the draws tell their material from its
// textures (src/legacymaterials.h), so materialOf / currentMaterial answer Grass for grass, dirt, sand,
// snow and rock (no reflections there), Other for everything else. Its draw hooks are installed
// at the first frame it is on. Ignored on every other game.
void legacyMaterials(bool on);
// The 2006 engine's draw hooks (the material of each draw) also for the minimap's Real look, which records the
// game's draws (misc/topview.cpp needs currentShader): with LegacyMaterials off they were never installed and
// Original's minimap got no draws at all (my test 2026-12-09). The hooks change nothing by themselves.
void legacyDrawHooks(bool on);
// LegacyWetDirtRoads (settings), once a frame: with LegacyMaterials, dirt roads answer Dirt (wet sheen and
// puddles as on Forever's dirt, no dry mirror) instead of Grass (dry like the rest of the ground).
void legacyWetDirtRoads(bool on);
// It is on and its draw hooks are in (false: off, another game, or the game's code not where expected).
bool legacyMaterialsActive();
// The draw being made is a car's (the table's Car class, by its textures; false without LegacyMaterials).
bool legacyCarDraw();
// The draw being made is grass by the table (its Grass class, not dirt roads that answer Grass; false
// without LegacyMaterials).
bool legacyGrassDraw();

// The free camera (cam 7 in replays, the editor's) is on. False without the hook.
bool freeCamActive();

// The race the game runs now (read only): none (menu, loading, a replay watched, the map editor), a solo
// race, a network race (LAN or internet: also spectating and the podium on a server), another race, or not
// readable. The class of the app's race (CTrackMania +0x454 on TMNF/TMUF, CurrentRace on the 2006 engine)
// by its name in the game's own class table, as Horizon Host's isOnline().
enum class RaceKind { None, Solo, Net, Other, Unknown };
RaceKind raceKind();
const char* raceClassName(); // the last race class seen, for the log ("" none)

// Counters of race (re)starts / map loads and of respawns (for the neon trail).
int raceResets();
int respawns();
// Counts the blocks the editor took out of the map (CasterShadows forgets the meshes it saw).
int blocksRemoved();

// The map is a Stadium map (always in Nations Forever; United Forever has six more
// environments).
bool stadium();

// The two water heights of this map: the water blocks' (always the same) and the sea level
// (from the map load or the plane the game renders the water reflection for; = blockY without
// a sea). False until a map load was seen (hooks unavailable): the shaders then guess by colour.
bool waterHeights(float& blockY, float& seaY);
// Counts map loads; mapComments() are the comments of the last loaded map (the map's author
// writes them in the editor), "" when it has none or its file can't be read (campaign maps
// sit in the game's packs).
int mapLoads();
std::string mapComments();
// Counts the times the game let go of its map (back to the menu, or before the next map), and
// whether a map is open now (race, replay or editor).
int mapCloses();
bool mapOpen();

// Where the player's car is drawn now (world space), while a race runs (also with the car off
// screen). False otherwise, or without the hooks (another game build). up (if given): the car's
// up axis in the world (unit length), its roof's way: on a banked curve, a wall or in a loop
// the road's up under the car.
bool carLocation(float position[3], float up[3] = nullptr);
// Where the race's opponent ghosts are drawn now (world positions; CTrackManiaRace +0x520, each
// CGameCtnGhost's CGameMobil +0x90, its vehicle's GetInterpolatedLocation, checked as carLocation
// checks it). The count, at most `max`; 0: none or not readable (and always on the 2006 engine).
int raceGhostPositions(float (*out)[3], int max);
// The scene items (CHmsItem) of the race's opponent ghosts: CGameCtnGhost +0x90 -> CGameMobil +0x14 ->
// CSceneMobil +0x28, one item for the whole car, body and wheels (docs/ghosts.md). A game draw whose
// currentItem() is one of them is a ghost's. The count, at most `max`; 0 on the 2006 engine or off a race.
int raceGhostItems(uintptr_t* out, int max);
// The scene item of the game draw being made (CHmsCorpus +0x48, set by CHmsCorpus::SetItem), 0 between draws.
uintptr_t currentItem();
// The car's whole pose, for the spray from its tyres: while a race runs the player's car (as
// carLocation), in the replay editor, its video export and replays the car the clip's cameras
// show. False otherwise.
struct CarPose {
    float position[3] = {};               // as carLocation's (about the height of the wheel centres)
    float forward[3] = {0.0f, 0.0f, 1.0f}; // the car's axes in the world, unit length
    float right[3] = {1.0f, 0.0f, 0.0f};  // (the side: its sign is the model's, the tyres are symmetric)
    float up[3] = {0.0f, 1.0f, 0.0f};
    // Where its tyres touch the road, in its axes from `position` (m): the front and the rear
    // axle along forward, half the track, the height along up (negative). Measured on the
    // environment's car standing at a start (wheelsMeasured), else the Stadium car's estimates.
    float frontAxle = 0.0f, rearAxle = 0.0f, halfTrack = 0.0f, contactHeight = 0.0f;
    bool wheelsMeasured = false;
    int source = 0; // 1 the race's player, 2 a clip's car
};
bool carPose(CarPose& pose);
// For the Misc page (src/misc), read only. The map open now (CGameCtnChallenge), null: none; the
// text of a CMwId in the game's memory (a block info's name, the map's UID), "" unreadable.
const void* currentMap();
std::string idText(const void* id);
// The map's UID (its CMwId at challenge +0xdc), "" none.
std::string currentMapUid();
// The UID of the map being loaded (inside its decoration's load, also in setNightAtLoad's callback,
// before SetChallenge makes it the current one), "" none.
std::string loadingMapUid();
// The 2006 engine (ESWC, Sunrise, Original), for the minimap (src/misc/mapview.cpp), read only. The open
// map's block list as it stands (its count and storage: a change means the editor changed the blocks),
// false: no map or not readable.
bool legacyMapBlockList(uint32_t& count, uintptr_t& data);
// The open map's blocks: each block's name (its info's file name without the extension, e.g.
// "StadiumRoadMain"), the grid cells it takes (its own units, already turned with it) and the map's cell
// size from its collection (Stadium 32 x 8 m). Every object told by its class before it is read; a block or
// unit that doesn't look like the game's is left out and counted.
struct LegacyMapBlocks {
    float cellSize = 0.0f, cellHeight = 0.0f; // m (the collection's SquareSize, SquareHeight)
    uint32_t count = 0;                       // blocks in the map's list
    uintptr_t data = 0;                       // the list's storage
    int unreadable = 0;                       // not a block, or its units not readable
    int originOnly = 0;                       // no units: only the block's own cell
    struct Block {
        int name = 0;                         // index into names
        int firstCell = 0, cellCount = 0;     // into cells (x, y, z each)
    };
    std::vector<std::string> names;
    std::vector<Block> blocks;
    std::vector<int> cells;
};
bool legacyMapBlocks(LegacyMapBlocks& out);
// The 2006 engine: a replay shows (the replay editor, or Nations ESWC's clip viewer: a replay watched or shot
// as a video) and no race's car is driven (misc/minimapblocks.h: legacyShown). The minimap's only screen.
bool legacyReplayShown();
// The 2006 engine: the car of the replay that shows (the app's ReplayRecord: the ghost the replay editor
// follows, else its first ghost with a car; its ReplayMobil, where the game draws it), source 2. False
// without a replay or when nothing there looks like the game's.
bool legacyReplayCarPose(CarPose& pose);
// The local player's race as the game's HUD keeps it (CTrackManiaPlayerInfo, the same layout in
// both builds): its clock and the race time at each checkpoint. False when no race checked its
// player within the last few seconds (a finished race stops checking soon after the finish).
struct RaceTimes {
    static constexpr int kMax = 128;
    int time = 0;          // race time now (ms): 0 before the start, the final time once finished
    bool started = false;  // the clock runs or ran
    bool finished = false;
    int passed = 0;        // checkpoints passed in this run, the finish included
    int count = 0;         // entries in times (checkpoints and finish; with laps, of all laps)
    int times[kMax] = {};  // race time at each of them (ms), -1 not yet
    const void* race = nullptr; // identifies the race (a new one: a new map or mode)
};
bool raceTimes(RaceTimes& out);
// The opponent ghost of the race with the best time (a solo race's ghosts: your best, a medal's, a
// replay's): its race time and the race time at each of its checkpoints. False: none.
bool raceGhostTimes(std::vector<int>& checkpoints, int& raceTime);
// The race's car speed now (m/s, the physics' world speed). False without a race or another build.
bool carSpeed(float& metresPerSecond);

// The comments of the map that is open now (race, replay or editor), read and written in the
// game's memory. Written comments are saved into the file when the author saves the map.
bool currentMapComments(std::string& comments);
bool setCurrentMapComments(const std::string& comments);

// Which of the cinematic hooks fired since the last call (bit 0 clip player, 1 clip viewer,
// 2 video export), for the log.
unsigned cinematicSources();

// The game's video export (replay editor, "Shoot video"), as its dialog set it up. The game
// renders each frame at the export's size into its own target, then copies it into the AVI
// at the end of the frame (CVisionViewportDx9::RenderFrameEnd): the mod's image is what it
// writes. Its clock runs at a fixed step instead of the real time.
struct VideoExport {
    int width = 0, height = 0; // the video's size
    float fps = 0.0f;
    bool hq = false;           // "high quality": supersampling, hqSamples x hqSamples samples
    int hqSamples = 1;         // per side (1 = none, the game takes at most 11)
    bool hqMotionBlur = false; // the dialog's motion blur
    bool subFrames = false;    // each rendered frame is one sample at its own moment, the game
                               // averages samplesPerVideoFrame of them (real motion blur)
    int samplesPerFrame = 1;   // main camera renders per rendered frame (sub-pixel samples, all
                               // into the same target; averaged by the game)
    int samplesPerVideoFrame = 1;
    bool writesVideo = true;   // false: a run that writes no video (DoShoot skipped the output)
    int stereo = 0;            // the dialog's 3D stereo mode (0 off)
    bool sound = false;        // the dialog's sound button (IsAudioStream, off by default): without it
                               // DoShoot skips its sound pass, the file gets no sound stream at all
    double step = 0.0;         // seconds the game's clock advances per rendered frame, 0 = real time
    double gameClock = 0.0;    // the game's clock (s), for the log
    double clipStart = 0.0, clipStop = 0.0; // the clip (s): the frames cover start .. stop, the sound
                               // pass 0 .. stop (it sets the clip's time from 0)
};
// The video export's file (the game's AVI writer, CVisionVideoAvi): the mod can write the
// frames and the sound into a file of its own. `file` identifies one export.
struct VideoFileHooks {
    void (*opened)(void* file, const wchar_t* path, bool ok) = nullptr; // the game made its .avi
    // The video starts (size already rounded up to 8, bottom-up BGR frames of bytesPerPixel):
    // true = the mod takes the frames; the game then opens no video stream (no codec dialog).
    bool (*videoOpen)(void* file, int width, int height, float fps, int bytesPerPixel) = nullptr;
    bool (*videoFrame)(void* file, const void* pixels) = nullptr; // true = taken
    void (*audioOpen)(void* file, const void* waveFormat) = nullptr; // WAVEFORMATEX without cbSize (16 bytes)
    void (*audioData)(void* file, const void* data, unsigned long blocks) = nullptr;
    void (*closed)(void* file) = nullptr; // the game is done with it (its .avi closed)
    // Asked at the end of a frame the game is about to write, after the frameEnd callback: true =
    // videoFrame will take the mod's own frame, so the game skips reading its image back
    // (GetRenderTargetData and the conversion); videoFrame then gets the last image it did read.
    bool (*ownFrameReady)(void* file) = nullptr;
    // The game's own image goes into its AVI (videoFrame did not take it): bottom-up rows of width x height x bytesPerPixel,
    // read back from the frame (its viewport's colour surface, after the motion blur's average and the overlay). The mod
    // may draw on it before it is written (Horizon's widgets). Not called when the header does not look like one.
    void (*gameImage)(void* pixels, int width, int height, int bytesPerPixel) = nullptr;
};
void setVideoFileHooks(const VideoFileHooks& hooks);
bool videoFileHooked(); // false: another build, the game's AVI as always

// The running export's sound button (the dialog's IsAudioStream, params +0x34): off, DoShoot skips its
// real-time sound pass after the frames. The mod turns it off when it mixes the sound itself while the
// frames render, and back on at the export's end (the dialog keeps the player's choice). False: no
// export runs or its settings are not where expected.
bool setVideoSound(bool on);

// True while the export runs (its fiber ran this frame or the one before), with its settings.
// False without the hook or when the game's memory doesn't look as expected.
bool videoExport(VideoExport& out);

// Whether the last export stopped at once because its clip has no end, and none was found for it (once per
// export). An endless clip whose blocks do end gets the last one's end instead (src/clipend.h).
bool takeExportWithoutEnd();

// Environment mods ("resource packs", Skins\<Environment>\Mod\*.zip): which one a map loads
// with. The game asks CGameCtnChallenge::GetModPackDesc at every map load (the load screen,
// then the decoration and its textures); the mod answers only there, never writing the map
// (its saved mod stays: the map's Chunk writes challenge +0x13c, which is never touched) nor the
// game's forced mods (CGameCtnApp +0x310, which a hosting game sends to its clients).
struct ModPackAsk {
    const char* environment = ""; // "Stadium", "Speed", ...
    const char* decoration = "";  // the map's decoration ("Day", "Sunset", "Night", ...; "" unknown)
    const wchar_t* mapMod = nullptr; // the map's own mod (the game's name for it), null: none
    bool loadScreen = false;      // the load screen's question (the decoration's comes right after)
};
struct ModPackAnswer {
    enum Kind { MapOwn, None, Pack } kind = MapOwn;
    std::wstring file;            // Pack: its file name in Skins\<environment>\Mod
    std::string note;             // for the log line ("" none)
};
void setModPackChooser(ModPackAnswer (*choose)(const ModPackAsk& ask));
bool modPacksHooked(); // false: another build, or the game's code not where expected
// What the last map loaded with, as its log line said ("" before the first map).
std::string modPackStatus();
// Whether the game has Skins\<environment>\Mod\<file> among its packs (it finds them at start:
// one added while it runs can't be used before the next start).
bool modPackKnown(const char* environment, const std::wstring& file);
// The loaded map's pack, switched without loading the map again: every texture of the
// environment gets the chosen pack's file (or the game's own) through the engine's path for a
// mod file that arrives while a map runs (CPlugBitmap::OnPackAvailable).
struct ModPackLive {
    bool possible = false;   // a map is loaded (not loading) and this build can
    bool differs = false;    // the choice now is not what its textures show
    std::string environment; // "Stadium"
    std::string shown;       // what its textures show ("DarkBlue.zip", "none")
    std::string wanted;      // what the choice gives for this map
};
ModPackLive modPackLive();
// Switches now (the game's thread, between frames). False with the reason in `status`; true with
// what was swapped ("Stadium: DarkBlue.zip -> NEONglowSTICKS.zip, 37 textures").
bool applyModPackNow(std::string& status);

} // namespace engine
} // namespace tmshaders
