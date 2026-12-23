#include "engine.h"
#include "blocklight.h"
#include "blockorder.h"
#include "gbx.h"
#include "hook.h"
#include "inlinehook.h"
#include "keys.h"
#include "log.h"
#include "perfcpu.h"
#include "selflit.h"
#include "filehash.h"
#include "legacygames.h"
#include "legacymaterials.h"
#include <windows.h>
#include <cstring>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <string>
#include <vector>
#include <cwchar>
#include <cstdio>
#include <intrin.h>
#include "blockdetail.h"
#include "clipend.h"
#include "grassreach.h"
#include "misc/minimapblocks.h"

namespace tmshaders {
namespace engine {
bool legacyBlockDetailFound(); // BlockDetail on the 2006 engine (below, with blockDetail)
bool legacyGrassReachFound();  // GrassReach on the 2006 engine (below, with grassReach)

namespace {

// TmForever.exe comes in two builds: Nations Forever and United Forever. Same code, shifted
// addresses. Link-time addresses (preferred base 0x00400000): TMNF from TmForever.map, TMUF
// found by matching TMNF's code (absolute addresses and call targets masked) and checked
// over 256 bytes.
constexpr uintptr_t kPreferredBase = 0x00400000;

enum SlotId { kFrameBegin, kCameraBegin, kCameraEnd, kOverlayZones, kFrameEnd, kViewMatrix, kProjection, kShadowsSet, kSlotCount };
enum SiteId { kClipTracks, kClipCams, kVideoShoot, kTileHeight, kRaceReset, kRespawn, kWaterPlane, kLoadDecoration, kSetChallenge, kFreeCam, kZClip, kDrawShader, kDrawPass, kLensFlare, kReadInput, kInterfaceSet, kLoadScene, kClipTriggers, kJumpTime, kRaceTriggers, kCacheUpToDate, kCacheSave, kAviOpen, kAviVideoOpen, kAviVideoWrite, kAviAudioOpen, kAviAudioWrite, kAviDestroy, kRemoveBlock, kBaseRgb, kModPackDesc, kLoadProgress, kMediaInterface, kSiteCount };

struct GameBuild {
    const char* name;
    uintptr_t viewportVTable;      // ??_7CVisionViewportDx9@@6B@
    uintptr_t slots[kSlotCount];   // the original functions in the vtable
    uintptr_t sites[kSiteCount];   // non-virtual functions, hooked inline
    uintptr_t handlers[kSiteCount]; // absolute address inside a prologue (its SEH handler, a global), or 0
    uintptr_t shaderLevel;         // word: GPU shader path (PC0..PC3)
    uintptr_t idGetString;         // const char* CMwId::GetString() const
    uintptr_t getFidFile;          // static CSystemFidFile* CSystemEngine::GetFidFile(const CMwNod*)
    uintptr_t fidFullName;         // void CSystemFidFile::GetFullName(CFastStringInt&, int, int) const
    uintptr_t emptyString;         // wchar_t*: the text of every empty CFastStringInt
    uintptr_t setString;           // void CFastStringInt::SetString(const SStringParamInt&)
    uintptr_t fxVTables[2];        // ??_7CSceneFxBloom@@6B@, ??_7CSceneFxColors@@6B@
    uintptr_t fxCanActive[2];      // their CanActive(CHmsCamera*) (vtable slot 32)
    uintptr_t systemConfig;        // CSystemConfig* CSystemConfig::s_SystemConfig
    uintptr_t clipGroupStop;       // void CGameCtnMediaClipViewer::ClipGroupStop()
    uintptr_t raceClipStop;        // void CGameRace::MediaClipStop()
    uintptr_t interpolatedLocation; // const GmIso4* CSceneMobil::GetInterpolatedLocation(CSceneSector*) const (vtable slot 32)
    uintptr_t coreCmdBuffer;       // CMwCmdBufferCore* CMwCmdBufferCore::TheCoreCmdBuffer (the game's clock)
    // CMotionManagerWeathers::UpdateAsync, the moon's branch: its calls of GmMat3::SetDOV (the
    // moon's direction) and GxLight::SetBaseRGB (its colour), and those two functions.
    uintptr_t moonDirectionCall, setDov, moonColorCall, setBaseRgb;
    uintptr_t shaderApplyVTable;   // ??_7CPlugShaderApply@@6B@ (the materials whose textures are read)
    // RenderFrameEnd's phase of its spread-out video read-back (a global, see kViewportVideoAsync);
    // RenderFrameEnd + kReadPhaseCheck writes it (mov [phase], ebp), checked before use.
    uintptr_t videoReadPhase;
    // CSceneVehicleCar's WheelGetCount, WheelGetAsyncGroundContactPos and VehicleAsyncWorldSpeedGet
    // (vtable slots 98, 101, 78): the car's mobil is checked against them before its wheels are
    // read (see kVehicleWheels).
    uintptr_t wheelCount, wheelContact, asyncSpeed;
    uintptr_t packManager;         // CSystemPackManager* CSystemEngine::s_PackManager (the game's packs: mods, skins, ...)
    // Resource packs switched live (applyModPackNow): CGameCtnCatalog::GetArticleFromIdent,
    // CSystemPackManager::SimpleGetPackElem, CPlugBitmap::OnPackAvailable (checked in each bitmap's
    // vtable before it is called); CGameCtnCollection::s_GlobalCatalog, and the loaded articles'
    // cache key CGameCtnArticle::s_LoadedArticles_DecoSkin / _DecoIdent.
    uintptr_t articleFromIdent, packElem, bitmapPackAvailable;
    uintptr_t globalCatalog, decoSkin, decoIdent;
    // ??_7CGameCtnMediaTracker@@6B@: the replay editor, told from the app's editor pointer (+0x414).
    uintptr_t mediaTrackerVTable;
    // CHmsItem::SetCountShadowTexCasted(uchar, int) and SetShadowFakeEnable(int): the game's own setters of an
    // item's shadow (what CTrackMania::VehicleSetVisibility calls to take a hidden car's shadow away).
    uintptr_t itemSetShadowTex, itemSetShadowFake;
    // void CAudioSound::Stop(): what the game's own UpdateListener calls to end the wind (see stopExportWind).
    uintptr_t audioSoundStop;
};

// Same in both builds: CGameCtnApp holds the current map (a reference), the map its comments.
constexpr size_t kAppChallenge = 0x198;      // CGameCtnChallenge* (CGameCtnApp::GetChallenge)
constexpr size_t kChallengeComments = 0x19c; // CFastStringInt (SHeaderThumbnail::FillHeaderUserData)

constexpr GameBuild kBuilds[] = {
    {"Nations Forever", 0x00bd10bc,
     {0x009a0990, 0x0099d750, 0x0099fe80, 0x009a2390, 0x009a4070, 0x0095ab40, 0x0095d530, 0x0095acc0},
     {0x00693e20, 0x00673e50, 0x006f4510, 0x0054e100, 0x004bedd0, 0x0047c0d0, 0x00991e30, 0x005a4f60, 0x005f6ed0, 0x00690d10, 0x0053fc80, 0x00971b10, 0x0096fd20, 0x00959260, 0x008fb190, 0x005e1d00, 0x007158e0, 0x00673cd0, 0x00574170, 0x005dee70, 0x005425a0, 0x00542eb0,
      0x0095a150, 0x00959d80, 0x0095a0f0, 0x00959fb0, 0x00959c40, 0x00959d50, 0x005a5ff0, 0x00834ec0, 0x005abea0, 0x0072aab0, 0x00664040},
     {0, 0x00aaf4e8, 0, 0, 0, 0, 0, 0x00a9cc20, 0x00aa3da8, 0, 0x00d731e0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x00a9cd20, 0, 0, 0x00ac1e72, 0}, 0x00d123ba, 0x00935400, 0x0041be40, 0x0042b590, 0x00bbf7dc,
     0x00903280, {0x00ba90e4, 0x00ba1cd4}, {0x00821c10, 0x007ea7d0}, 0x00d54380, 0x006736d0, 0x005de270, 0x007b38f0, 0x00d731e0,
     0x00573324, 0x008e17c0, 0x00573368, 0x00834ec0, 0x00baf1bc, 0x00d77c78, 0x007bf6b0, 0x007bf720, 0x007bff70, 0x00d54250,
     0x005a0db0, 0x0043d360, 0x00845f00, 0x00d69674, 0x00d69e48, 0x00d69e94,
     0x00b78bd4,
     0x0053d7b0, 0x0053b760, 0x0079f440},
    {"United Forever", 0x00bd109c,
     {0x009a0710, 0x0099d4d0, 0x0099fc00, 0x009a2110, 0x009a3df0, 0x0095aad0, 0x0095d440, 0x0095ac50},
     {0x00693ff0, 0x00673f70, 0x006f44e0, 0x0054e030, 0x004bea30, 0x0047bed0, 0x00991bd0, 0x005a5100, 0x005f7010, 0x00690ee0, 0x0053fab0, 0x009719e0, 0x0096fbf0, 0x009591f0, 0x008fb9c0, 0x005e1da0, 0x00715780, 0x00673df0, 0x005741f0, 0x005deef0, 0x00542450, 0x00542d60,
      0x0095a0e0, 0x00959d10, 0x0095a080, 0x00959f40, 0x00959bd0, 0x00959ce0, 0x005a6190, 0x00834ce0, 0x005ac030, 0x0072a970, 0x00664070},
     {0, 0x00aaeee8, 0, 0, 0, 0, 0, 0x00a9c620, 0x00aa37a8, 0, 0x00d74840, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x00a9c720, 0, 0, 0x00ac1872, 0}, 0x00d1442a, 0x00935290, 0x0041be50, 0x0042b680, 0x00bbf7bc,
     0x00903a90, {0x00ba90c4, 0x00ba1cb4}, {0x00821ab0, 0x007ea3b0}, 0x00d559e0, 0x006737f0, 0x005de340, 0x007b3500, 0x00d74840,
     0x005733a4, 0x008e2010, 0x005733e8, 0x00834ce0, 0x00baf19c, 0x00d792d8, 0x007bf1d0, 0x007bf240, 0x007bfa70, 0x00d558b0,
     0x005a0f90, 0x0043d3e0, 0x00846020, 0x00d6acd4, 0x00d6b4a8, 0x00d6b4f4,
     0x00b78bcc,
     0x0053d5e0, 0x0053b5d0, 0x0079ef70},
};
const GameBuild* g_build = nullptr;

// The older games on the 2006 engine (src/legacygames.h): TrackMania Nations ESWC (unofficial 1.80
// patch), TrackMania Sunrise (Windows 10 community repack) and TrackMania Original (Online Patch v2).
// One community exe each, told by its SHA-256 (legacy::kExes); any other build of these games is
// refused (the mod stays off there, plugin.cpp). Their engine has no CGameCtn* classes, no
// MediaTracker, and its CVisionViewportDx9 has fewer virtual functions (no RenderCameraDepTextures;
// ComputeDriverProjection gets no camera). Everything the mod hooks or reads there is in one
// LegacyEngine per game; the code that uses it is the same for the three (legacy* below).
struct LegacySlot {
    int index;
    uintptr_t function;
};
struct LegacyCode {
    uintptr_t address;   // 0: not known in this game
    unsigned char bytes[8];
    size_t size;         // its first bytes, checked before it is hooked or called
};
struct LegacyEngine {
    legacy::Game game;
    const char* tag;     // the log's "engine (eswc)"
    // CVisionViewportDx9's vtable and the slots hooked (each checked against its function).
    uintptr_t viewportVTable;
    LegacySlot frameBegin, cameraBegin, cameraEnd, overlayZones, frameEnd, viewMatrix, projection;
    // CInputPortDx8's read of one DirectInput device: cdecl (port, buffer, size), answers the HRESULT.
    LegacyCode readInput;
    // The app (CTrackMania : CConstructionGame) and its members.
    uintptr_t gamePointer;
    size_t gameNetwork, gameChallenge, gameRace, gameEditor;
    size_t gameClipViewer;  // a replay watched or shot as a video (0: not known)
    size_t challengeName;   // CConstructionChallenge::ChallengeName (CFastStringInt: size, text)
    // CConstructionRace / CTrackManiaRace / CTrackManiaRace1P.
    size_t racePlayers, raceGame, raceLapTimes, raceClock, raceStarts, raceRespawns, raceBestGhost, raceCurrentGhost;
    size_t ghostMobil;
    // The local player's info: the network's infos, its PlayerType 0.
    size_t networkInfos, infoPlayerType;
    size_t infoStart, infoFinalTime, infoLapStart, infoLapFinalTime, infoState, infoCheckpoints, infoPassed, infoPlayer;
    size_t playerMobil, playerInfo;
    size_t infoRespawns;    // the info's own respawn counter (0: none; ESWC counts them on the race)
    // The car: its item, the corpus's location and speed, the tree's visible bit, the shadow word.
    size_t mobilItem, itemCorpora, corpusLocation, corpusDyna, dynaState, stateSpeed;
    size_t itemMainCorpus, corpusTree, treeFlags, itemShadowWord;
    LegacyCode setShadowTex, setShadowFake; // CHmsItem::SetCountShadowTexCasted, SetShadowFakeEnable (thiscall)
    LegacyCode setChallenge;                // CConstructionGame::SetChallenge(challenge) (thiscall)
    bool stadiumOnly;                       // ESWC: Stadium only; Sunrise and Original: other environments
    // The replay's "Shoot video" (read only, legacyVideoExport): the app's shooter while an export runs
    // (its vtable), the viewport's video flags (output requested, stream open), the core whose fixed
    // tick steps the game's clock during the frames.
    size_t gameShooter;
    uintptr_t shooterVTable;
    size_t viewportVideoRequested, viewportVideoOpen;
    uintptr_t corePointer;
    // The export's AVI writer (the viewport's stream object at +0x134, thiscall; the same class and
    // the same 0x64-byte state as TMNF's CVisionVideoAvi, so TMNF's detours take it as it is): create
    // the file (CFastStringInt path), VideoOpen (&w, &h, fps, alpha), VideoWrite (bottom-up BGR),
    // AudioOpen (WAVEFORMATEX), AudioWrite (data, blocks), Close (both streams and the file; at the
    // export's end, after a failed create, from the destructor). All six or none.
    LegacyCode aviOpen, aviVideoOpen, aviVideoWrite, aviAudioOpen, aviAudioWrite, aviClose;
    // The draw census (dev.ini LegacyCensus=1, see legacyCensusDraw): CDx9ShaderKeeper::UpdateAndRender
    // (thiscall: shader, corpus, tree, visual keeper; ret 0x10) and ShadeVisualForCurrentPass (thiscall:
    // the delayed visual, its shader at +0x10; ret 4); CPlugTree's Shader, CSystemFidsFolder's DirName,
    // CConstructionChallenge's Decoration.
    LegacyCode drawTree, shadeVisual;
    size_t treeShader, folderName, challengeDecoration;
    // The scene's lamps (census only, read, nothing called): the global of the viewport drawing now and
    // its zone (CHmsZone) member, as ShadeVisualForCurrentPass reads them before it picks the two lights
    // nearest to a visual (the zone read at ESWC 0x00804f87, Sunrise 0x006ece88, Original 0x006ec118).
    uintptr_t currentViewport;
    size_t viewportZone;
    // BlockDetail (2.1): CPlugTreeVisualMip::s_ScaleZ, the block meshes' distance scale (a float global,
    // 1.0), and where the mip's level choice multiplies by it (fmul dword ptr [s_ScaleZ], checked first).
    // Found three ways in each exe: the viewport's MipScaleZ parameter hands out its address (mov [eax],
    // s_ScaleZ), its setter puts 1.0 back, the TargetFps adaptation scales it; ESWC's ApplySystemConfig also
    // copies the display config's GeomLodScaleZ (+0x78) into it (0x00431c23); Sunrise and Original have no
    // such setting. The level choice (the mip's RenderBefore, ret 0x18) takes the block's distance times
    // s_ScaleZ into +0xc8 and picks the level from it, as Forever's SetQualityFromMinZ.
    uintptr_t mipScaleZ, mipScaleZRead;
    // ViewDistance (2.1): CHmsCamera::ZClipCompute (thiscall speed, frustum, rect; ret 0xc), the same
    // function as Forever's with its members 0x14..0x18 further on (zclipLayout); its first bytes read the
    // core's tick (mov eax, [core]; mov eax, [eax+tick]). Callers: ESWC 0x0042e745 and 0x00826f3a,
    // Sunrise 0x004344c5 and 0x0071186a, Original 0x00434605 and 0x00710bda.
    LegacyCode zclip;
    // DisableGameFX (2.1): CSceneFxColors (class 0x0a034000), the game's colour filter, and its
    // CanActive(CHmsCamera*) (Forever's slot 32: first the base CSceneFx check, then the viewport's FX
    // switch). The 2006 engine has no CSceneFxBloom; its glow is CSceneFxVisionK, which Forever's
    // DisableGameFX leaves alone too.
    uintptr_t colorsVTable;
    LegacySlot colorsCanActive;
    // Auto photo mode (2.1): CGameControlCameraFree::SetIsActive(int), Forever's free camera setter (class
    // 0x0306d000; its vtable ESWC 0x00b5d098 slot 37, Sunrise 0x00a27b30 and Original 0x00a23af0 slot 36),
    // and CGameControlCamera's IsActive (reflection: +0x58 in ESWC, +0x6c in Sunrise and Original).
    LegacyCode freeCamSetActive;
    size_t cameraIsActive;
    // GrassReach (2.1.1): the detail grass's far distance is its CPlugTreeVisualMip's LevelsFarZ (see
    // grassReachSee). Where the mips are seen before their level is picked: the mip's RenderBefore (its
    // vtable's slot, the level choice inline), the packed cells' level choice SetQualityFromMinZ (one call),
    // and the cells' cull-and-render (its calls), whose "whole cell coarse" check reads the cell's threshold
    // (+0x48; its trees +0x4c, 32 bytes each, the mip at +4, as Forever's). The mip's level trees and far
    // distances ({count, data} at levels / farZ), and SetDistributionFromFarZs (thiscall, no argument) that
    // rebuilds the level lookup from them. All zero: not known in this game (Sunrise and Original have no
    // fence grass: no CPlugModelFences class).
    struct {
        uintptr_t mipVTable;
        LegacySlot mipRenderBefore;
        uintptr_t qualityCall, setQuality;
        uintptr_t cellCalls[3], cellRender;
        LegacyCode setDistribution;
        size_t mipLevels, mipFarZ;
    } grass;
    // The minimap (2.1.1), read only, nothing hooked: the offsets that differ between the games, each from the
    // game's own reflection table (given at each game below). The map's Blocks (+0x74), the block and its units are the same in all
    // three (legacyMapBlocks). The addresses given are the parameter id's word in that record (type at -4, the
    // offset at +8, the name's pointer at +0xc). CConstructionGame::ReplayRecord (the replay that is open: the app's replay load
    // reads it, ESWC 0x006e9f54 -> CConstructionReplayRecord::Challenge +0x60 at 0x0068c380, and hands the map
    // to SetChallenge), CConstructionReplayRecord::Ghosts ({count, data} of CConstructionGhost), the replay
    // editor's GhostRefIndex (the ghost it follows), CConstructionChallenge::Collection and
    // CConstructionCollection::SquareSize (SquareHeight the float after it). The ghost's ReplayMobil is
    // ghostMobil above (CGameGhost +0x64 in all three).
    struct {
        size_t gameReplayRecord, recordGhosts, editorGhostRef, challengeCollection, collectionSquareSize;
    } minimap;
};

// TrackMania Nations ESWC, TmNationsESWC.exe of the unofficial 1.80 patch (2021, reports 0.1.7.9).
//
// The viewport's vtable: the class's registration (push create, push "CVisionViewportDx9", call
// CMwClassInfo at 0x007ee4e9), its create function 0x007eef60, the constructor 0x007d2800
// (mov [ebp], 0x00af5cd8). The slots matched one by one against TmForever.map's names: the same
// order, the same return sizes (ret 0/8/4/4/4/8/0/4/8), the same log strings (FrameBegin's
// "[Dx9] Driver is reporting VideoFree=", FrameEnd's "%s\%s%04d.dds" and its EndScene/Present),
// ComputeDriverViewMatrix byte for byte TMNF's (SHmsCameraLocation: +0x00 GmIso4, +0x60 the matrix,
// flags +0xa0), ComputeDriverProjection TMNF's without the camera (SHmsCameraProjection: +0x00 the
// GmMat4, +0x40 its transpose, as TMNF; flags at +0x8c instead of +0xcc).
//
// The input read: TMNF's DeviceReadHardwareCurState, the same cdecl (port, buffer, size), the same
// three callers: keyboard 0x100 bytes, mouse, pad (push ebx; mov ebx, [esp+8]).
//
// The app: CConstructionGame's constructor (0x007086a0) stores it at 0x00caee50 (mov [0x00caee50],
// esi at 0x00708873), the destructor clears it (0x0070908c). CConstructionGame (reflection): Network
// +0x100, Challenge +0x11c (SetChallenge below), CurrentRace +0x140; CTrackMania's Editor +0x2e4
// (CTrackMania::SetEditor 0x006f3dc0). The replay editor is made at 0x006e9fb3, handed to SetEditor
// at 0x006e9fc6. A replay watched or shot as a video: the app's clip viewer at +0x128 (made at
// 0x006ea968 and, for "Shoot video", at 0x006e74fc, both stored with the ref setter 0x0072fe50;
// cleared when it ends). The map's ChallengeName (m_Name) +0x124.
//
// CConstructionRace / CTrackManiaRace: Players +0x20 (CFastBuffer: count, data; LocalPlayerMobil reads
// data[0]->Mobil, 0x006d2590), Game +0x40; the race's clock +0x33c (ms: OnCheckpoint 0x006d9c80 and
// OnFinishLine 0x006d9f50 take clock - start as the race time), +0x194 set: the times count from the
// lap's start; the local player's starts +0x4dc (OnStartLine 0x006d9be0: inc, local player only) and
// respawns +0x4e0 (RespawnPlayer 0x006d98f0, vtable slot 87 of every race class, also called by
// ResetPlayer 0x006d9670: inc, local player only). CTrackManiaRace1P (reflection): BestRaceGhost
// +0x6e8, CurrentRaceGhost +0x6ec, CConstructionGhost whose CGameGhost::ReplayMobil is at +0x64.
//
// The local player's info: Network +0x1a4 -> its first entry, when its PlayerType (+0xd8) is 0
// (CTrackManiaRace::GetLocalPlayerInfo 0x0071c730 -> 0x009cf460). CTrackManiaPlayerInfo (reflection):
// RaceStartTime +0x1f0, RaceTime +0x1f4 (the final time), LapStartTime +0x1fc, LapTime +0x200,
// RaceState +0x25c (0 before the start, 1 running, 2 finished: 0x0071b350 from OnStartLine and
// OnFinishLine); the race time at each checkpoint, a CFastBuffer at +0x244 ({time, score} each, -1 not
// yet: 0x0071b790; written by 0x0071b3c0 from InternalOnCheckpoint 0x006da800), the checkpoints passed
// in this run +0x284 (the finish included; zeroed with the info, 0x0071b860); its player +0x180
// (CConstructionPlayer::SetPlayerInfo 0x007b2df0 links both ways, player +0x34). CGamePlayer::Mobil +0x24.
//
// The car (CSceneToyVehicleTrackMania): CSceneMobil::Item +0x3c (a CHmsItem), the item's corpora
// (Corpuss: CFastBuffer at +0x24), the first one's location (CHmsZoneElem::Location +0x18, a GmIso4:
// the 3x3 rotation, then the position at +0x24). CSceneMobil::GetInterpolatedLocation (0x0059b9a0, not
// virtual here) returns exactly that with no sector: where the car is drawn. Its speed: the corpus's
// dynamic body (+0x48) -> its state (+0x32c), the world speed at +0x40 (m/s, 0x00452f00; times the
// transposed rotation, its z times 3.6 is the HUD's km/h: 0x005fc940, so forward is the model's z).
//
// Hide car: CSceneMobil::Hide (0x0059bdb0, what the car's own Hide calls first) clears bit 3 of the
// mobil's tree (item +0x50 -> +0x64: CPlugTree +0x9c, 0x005f6730), Show (0x0059bda0) sets it. The car's
// own Hide (0x005f9690) also stops its physics (+0x5cc), so only that bit is changed here. Its shadow:
// CHmsItem +0x48 (shadow textures in the low byte, bit 23; fake shadow bit 27: the word TMNF keeps at
// +0x18) through the item's own setters SetCountShadowTexCasted and SetShadowFakeEnable (TMNF's code,
// +0x48 for +0x18; their cases of CHmsItem's parameter setter 0x0043fb20).
//
// CConstructionGame::SetChallenge(challenge) (AddRef the new one, Release the old, store it at +0x11c):
// the map the game runs (race, replay, editor), null back to the menu. Callers 0x006e70c0, 0x006e7123,
// 0x006eb6d6, 0x007101f9 (null), 0x00718a08 (a replay opened).
constexpr LegacyEngine kEswcEngine = {
    legacy::Game::Eswc, "eswc", 0x00af5cd8,
    {80, 0x007de0f0}, {81, 0x007de650}, {86, 0x007e2fc0}, {87, 0x007e33f0}, {88, 0x007e3fd0}, {89, 0x007d77d0}, {90, 0x007d7800},
    {0x00465460, {0x53, 0x8b, 0x5c, 0x24, 0x08}, 5},
    0x00caee50, 0x100, 0x11c, 0x140, 0x2e4, 0x128, 0x124,
    0x20, 0x40, 0x194, 0x33c, 0x4dc, 0x4e0, 0x6e8, 0x6ec, 0x64,
    0x1a4, 0xd8,
    0x1f0, 0x1f4, 0x1fc, 0x200, 0x25c, 0x244, 0x284, 0x180,
    0x24, 0x34, 0,
    0x3c, 0x24, 0x18, 0x48, 0x32c, 0x40,
    0x50, 0x64, 0x9c, 0x48,
    {0x00441de0, {0x8b, 0x41, 0x48, 0x8a, 0x54, 0x24, 0x04}, 7}, {0x00441eb0, {0x8b, 0x41, 0x48, 0x33, 0xd2, 0x56}, 6},
    {0x00710290, {0x56, 0x57, 0x8b, 0x7c, 0x24, 0x0c}, 6},
    true,
    0x12c, 0x00af5570, 0x4a8, 0x4b4, 0x00c961a8,
    {0x007d22e0, {0x56, 0x8b, 0xf1, 0x8b, 0x46, 0x04, 0x83, 0x38}, 8}, {0x007d2340, {0x81, 0xec, 0x00, 0x01, 0x00, 0x00}, 6}, {0x007d2650, {0x56, 0x8b, 0xf1, 0x8b, 0x46, 0x04, 0x8b, 0x48}, 8},
    {0x007d2540, {0x81, 0xec, 0xcc, 0x00, 0x00, 0x00}, 6}, {0x007d26a0, {0x57, 0x8b, 0xf9, 0x8b, 0x47, 0x04, 0x8b, 0x48}, 8}, {0x007d2770, {0x56, 0x8b, 0xf1, 0xe8, 0x78, 0xff, 0xff, 0xff}, 8},
    {0x00807d10, {0x81, 0xec, 0x00, 0x02, 0x00, 0x00}, 6}, {0x00804ed0, {0x81, 0xec, 0xf8, 0x00, 0x00, 0x00}, 6}, 0x94, 0x40, 0x130,
    0x00cb1470, 0x30c,
    0x00bdfab8, 0x00500a72,
    {0x00434b90, {0xa1, 0xa8, 0x61, 0xc9, 0x00, 0x8b, 0x80, 0xc8}, 8},
    0x00ae8db0, {36, 0x005f2280},
    {0x009e6f30, {0x8b, 0x44, 0x24, 0x04, 0x3b, 0x41, 0x58, 0x74}, 8}, 0x58,
    // GrassReach. CPlugTreeVisualMip's vtable 0x00add3e8 (GetMwClassId 0x004ffd00: 0x09015000), slot 57 its
    // RenderBefore 0x00500a00 (ret 0x18; the level from the distance times s_ScaleZ at 0x00500a72). The packed
    // cells: 0x00442b50 (thiscall cell, flag; ret 8) compares the cell's distance with +0x48 at 0x00442bd2 and
    // asks each tree's SetQualityFromMinZ 0x004438c0 at 0x00442c5a; called at 0x004428b4, 0x00443ac4, 0x00443f97.
    // Levels {+0xb0, +0xb4}, far distances {+0xbc, +0xc0}; SetDistributionFromFarZs 0x00500b10.
    {0x00add3e8, {57, 0x00500a00}, 0x00442c5a, 0x004438c0, {0x004428b4, 0x00443ac4, 0x00443f97}, 0x00442b50,
     {0x00500b10, {0x83, 0xec, 0x20, 0x53, 0x55, 0x56, 0x8b, 0xf1}, 8}, 0xb0, 0xbc},
    // The minimap. Reflection records: ReplayRecord 0x00c2f054 (+0x144), Ghosts 0x00c16ca4 (+0x48), GhostRefIndex
    // 0x00c31d18 (+0x13c), Collection 0x00c2c944 (+0xb0), SquareSize 0x00c2d378 (+0x74; SquareHeight 0x00c2d39c
    // +0x78), Blocks 0x00c2c99c (+0x74), ReplayMobil 0x00c856f4 (+0x64).
    {0x144, 0x48, 0x13c, 0xb0, 0x74}};
// TrackMania Sunrise, TmSunrise.exe of the Windows 10 community repack (SHA-256 e59dfc7e...). Ported
// from ESWC (2026-11-12, static): the viewport from its registration and constructor
// (mov [ebp], 0x00a31b68) and its GetMwClassId; 122 slots against ESWC's 124, every hooked one ESWC's
// index - 2, the same functions (ret sizes, log strings; ComputeDriverViewMatrix and
// ComputeDriverProjection instruction for instruction ESWC's, still no camera argument). The input
// read, SetChallenge (stores +0x10c) and the shadow setters (the word at +0x4c) are ESWC's code with
// other offsets. Members from the reflection tables and the code using them: CTrackManiaRace is
// smaller (Game +0x3c, lap flag +0x184, the clock +0x2d0 that OnCheckpoint subtracts the info's start
// from), CTrackManiaPlayerInfo too (ESWC - 0x34: start +0x1bc, RaceState +0x228 set by 0x00838e00
// with 0/1/2 as in ESWC, checkpoint times +0x210, passed +0x248, its player +0x14c), the network's
// infos +0x188 with PlayerType +0xa4 (GetLocalPlayerInfo 0x0082aeb0). CHmsItem from +0x48 on is 4
// bytes longer: main corpus +0x54, its tree +0x68, the tree's flags +0xa0 (Show 0x0059c0b0 sets bit
// 3). No starts or respawns counter on the race: RespawnPlayer 0x007ec270 counts the info's +0x1d4
// (at most 999). No CCtnMediaClipViewer: a replay watched or shot is the replay editor.
constexpr LegacyEngine kSunriseEngine = {
    legacy::Game::Sunrise, "sunrise", 0x00a31b68,
    {78, 0x006c9230}, {79, 0x006c97d0}, {84, 0x006cdd40}, {85, 0x006ce170}, {86, 0x006ced50}, {87, 0x005e88e0}, {88, 0x005e8910},
    {0x004cf530, {0x53, 0x8b, 0x5c, 0x24, 0x08}, 5},
    0x00bcce50, 0x100, 0x10c, 0x12c, 0x29c, 0, 0x128,
    0x20, 0x3c, 0x184, 0x2d0, 0, 0, 0x46c, 0x470, 0x64,
    0x188, 0xa4,
    0x1bc, 0x1c0, 0x1c8, 0x1cc, 0x228, 0x210, 0x248, 0x14c,
    0x24, 0x34, 0x1d4,
    0x3c, 0x24, 0x18, 0x48, 0x32c, 0x40,
    0x54, 0x68, 0xa0, 0x4c,
    {0x004bd6e0, {0x8b, 0x41, 0x4c, 0x8a, 0x54, 0x24, 0x04}, 7}, {0x004bd7b0, {0x8b, 0x41, 0x4c, 0x33, 0xd2, 0x56}, 6},
    {0x0081c820, {0x56, 0x57, 0x8b, 0x7c, 0x24, 0x0c}, 6},
    false,
    0x11c, 0x00a4ff00, 0x4f4, 0x500, 0x00b8b4f8,
    {0x0075b9d0, {0x56, 0x8b, 0xf1, 0x8b, 0x46, 0x04, 0x83, 0x38}, 8}, {0x0075ba30, {0x81, 0xec, 0x00, 0x01, 0x00, 0x00}, 6}, {0x0075bd40, {0x56, 0x8b, 0xf1, 0x8b, 0x46, 0x04, 0x8b, 0x48}, 8},
    {0x0075bc30, {0x81, 0xec, 0xcc, 0x00, 0x00, 0x00}, 6}, {0x0075bd90, {0x57, 0x8b, 0xf9, 0x8b, 0x47, 0x04, 0x8b, 0x48}, 8}, {0x0075be60, {0x56, 0x8b, 0xf1, 0xe8, 0x78, 0xff, 0xff, 0xff}, 8},
    {0x006eff50, {0x81, 0xec, 0xb8, 0x01, 0x00, 0x00}, 6}, {0x006ecdd0, {0x81, 0xec, 0xf8, 0x00, 0x00, 0x00}, 6}, 0x98, 0x58, 0x134,
    0x00ba9860, 0x328,
    0x00acdc98, 0x004a5eb2,
    {0x004a4a20, {0xa1, 0xf8, 0xb4, 0xb8, 0x00, 0x8b, 0x80, 0xd0}, 8},
    0x00a2c3c8, {38, 0x005791c0},
    {0x0051c450, {0x8b, 0x44, 0x24, 0x04, 0x3b, 0x41, 0x6c, 0x74}, 8}, 0x6c,
    {},
    // The minimap. Reflection records: ReplayRecord 0x00b509b8 (+0x130), Ghosts 0x00b3c5b4 (+0x40), GhostRefIndex
    // 0x00b651a8 (+0x110), Collection 0x00b4fe04 (+0xb4), SquareSize 0x00b4d908 (+0x70; SquareHeight 0x00b4d92c
    // +0x74), Blocks 0x00b4fe5c (+0x74), ReplayMobil 0x00adccfc (+0x64).
    {0x130, 0x40, 0x110, 0xb4, 0x70}};
// TrackMania Original, TMORIGINAL.EXE of GreffMASTER's Online Patch v2 (SHA-256 75e129d7...), built on
// Sunrise's code: the same layout as Sunrise (496 of its 514 named classes have the same members),
// other addresses (the viewport's vtable 0x00a2db28, the app 0x00bc8084), the race's clock at +0x2b8
// and CTrackManiaRace1P's ghosts at +0x418 / +0x41c (its race classes are shifted).
constexpr LegacyEngine kOriginalEngine = {
    legacy::Game::Original, "original", 0x00a2db28,
    {78, 0x006c8580}, {79, 0x006c8b20}, {84, 0x006cd090}, {85, 0x006cd4c0}, {86, 0x006ce0a0}, {87, 0x005e8440}, {88, 0x005e8470},
    {0x004cf5e0, {0x53, 0x8b, 0x5c, 0x24, 0x08}, 5},
    0x00bc8084, 0x100, 0x10c, 0x12c, 0x29c, 0, 0x128,
    0x20, 0x3c, 0x184, 0x2b8, 0, 0, 0x418, 0x41c, 0x64,
    0x188, 0xa4,
    0x1bc, 0x1c0, 0x1c8, 0x1cc, 0x228, 0x210, 0x248, 0x14c,
    0x24, 0x34, 0x1d4,
    0x3c, 0x24, 0x18, 0x48, 0x32c, 0x40,
    0x54, 0x68, 0xa0, 0x4c,
    {0x004bd630, {0x8b, 0x41, 0x4c, 0x8a, 0x54, 0x24, 0x04}, 7}, {0x004bd700, {0x8b, 0x41, 0x4c, 0x33, 0xd2, 0x56}, 6},
    {0x0081aca0, {0x56, 0x57, 0x8b, 0x7c, 0x24, 0x0c}, 6},
    false,
    0x11c, 0x00a4bbc0, 0x4f4, 0x500, 0x00b86758,
    {0x0075a870, {0x56, 0x8b, 0xf1, 0x8b, 0x46, 0x04, 0x83, 0x38}, 8}, {0x0075a8d0, {0x81, 0xc4, 0x00, 0xff, 0xff, 0xff}, 6}, {0x0075abe0, {0x56, 0x8b, 0xf1, 0x8b, 0x46, 0x04, 0x8b, 0x48}, 8},
    {0x0075aad0, {0x81, 0xc4, 0x34, 0xff, 0xff, 0xff}, 6}, {0x0075ac30, {0x57, 0x8b, 0xf9, 0x8b, 0x47, 0x04, 0x8b, 0x48}, 8}, {0x0075ad00, {0x56, 0x8b, 0xf1, 0xe8, 0x78, 0xff, 0xff, 0xff}, 8},
    {0x006ef1e0, {0x81, 0xc4, 0x48, 0xfe, 0xff, 0xff}, 6}, {0x006ec060, {0x81, 0xc4, 0x08, 0xff, 0xff, 0xff}, 6}, 0x98, 0x58, 0x134,
    0x00ba4ab0, 0x328,
    0x00ac9970, 0x004a5ef2,
    {0x004a4a60, {0xa1, 0x58, 0x67, 0xb8, 0x00, 0x8b, 0x80, 0xd0}, 8},
    0x00a28388, {38, 0x00578ca0},
    {0x0051bef0, {0x8b, 0x44, 0x24, 0x04, 0x3b, 0x41, 0x6c, 0x74}, 8}, 0x6c,
    {},
    // The minimap, as Sunrise. Reflection records: ReplayRecord 0x00b4c018 (+0x130), Ghosts 0x00b3809c (+0x40),
    // GhostRefIndex 0x00b60528 (+0x110), Collection 0x00b4b464 (+0xb4), SquareSize 0x00b490e8 (+0x70;
    // SquareHeight 0x00b4910c +0x74), Blocks 0x00b4b4bc (+0x74), ReplayMobil 0x00ad8994 (+0x64).
    {0x130, 0x40, 0x110, 0xb4, 0x70}};
constexpr const LegacyEngine* kLegacyEngines[] = {&kEswcEngine, &kSunriseEngine, &kOriginalEngine};
const LegacyEngine* g_legacy = nullptr;  // the game runs on the 2006 engine, hooked
const legacy::Exe* g_legacyExe = nullptr; // its exe entry (also when refused)
bool g_legacyRefused = false;           // one of those games, but not the supported exe: the mod stays off
char g_legacyRefusal[320] = "";

struct Slot {
    int index;
    SlotId id;
    const char* name;
};

constexpr Slot kRenderFrameBegin = {93, kFrameBegin, "RenderFrameBegin"};
constexpr Slot kRenderCameraBegin = {95, kCameraBegin, "RenderCameraBegin"};
constexpr Slot kRenderCameraEnd = {100, kCameraEnd, "RenderCameraEnd"};
constexpr Slot kRenderOverlayZones = {101, kOverlayZones, "RenderOverlayZones"};
constexpr Slot kRenderFrameEnd = {102, kFrameEnd, "RenderFrameEnd"};
constexpr Slot kComputeDriverViewMatrix = {103, kViewMatrix, "ComputeDriverViewMatrix"};
constexpr Slot kComputeDriverProjection = {104, kProjection, "ComputeDriverProjection"};
constexpr Slot kRenderShadowsSet = {76, kShadowsSet, "RenderShadowsSet"};

// Non-virtual functions, hooked inline. The prologue bytes are checked before patching and
// must be whole instructions that still work when copied (they run again in the trampoline).
// handlerAt: offset of the build's handler address in the prologue (it moves with the
// module), or -1.
struct InlineSite {
    SiteId id;
    unsigned char prologue[12];
    size_t length;
    int handlerAt;
    const char* name;
};
constexpr InlineSite kClipTracksUpdate = {kClipTracks, {0xd9, 0xe8, 0x83, 0xec, 0x08}, 5, -1, "CGameCtnMediaClipPlayer::TracksUpdate"};
constexpr InlineSite kClipViewerCams = {kClipCams, {0x6a, 0xff, 0x68, 0, 0, 0, 0}, 7, 3, "CGameCtnMediaClipViewer::UpdateCams"};
constexpr InlineSite kVideoShootSite = {kVideoShoot, {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8}, 6, -1, "CGameCtnMediaVideoShooter::DoShoot"};
// The export's settings (the same in both builds, from DoShoot): the shooter holds the dialog's
// CGameCtnMediaVideoParams at +0x4c (Fps +0x14, Width +0x18, Height +0x1c, Hq +0x20,
// HqSampleSize +0x24, HqMB +0x28, IsAudioStream +0x34, Stereo3d +0x38, from its parameter table); +0x14 set means
// this run opens no video output. With Hq and a sample size n > 1 the camera gets a
// CSceneFxSuperSample of n x n (n at most 11). With HqMB and n x n >= 9 the samples are spread
// over time ("external loop"): every rendered frame is one sample, the clock advances by
// 1 / (fps n n), and only the last of them is written. Otherwise its FxRender renders the
// camera n x n times within the frame, each with a sub-pixel offset, into the same texture.
constexpr size_t kShooterNoVideo = 0x14;
// The clip's start and end (ms, CMwTimer::SecondsToMwTime of the clip's StartTimeGet / StopTimeGet).
// The frames run from the start; the sound pass sets the clip's time from 0 instead (DoShoot,
// state 0x184: tick - tick at the capture's start), so with a start above 0 its sound begins earlier.
constexpr size_t kShooterClipStart = 0x30;
constexpr size_t kShooterClipStop = 0x38;
constexpr size_t kShooterParams = 0x4c;
// The clip it shoots: +0x20 the CGameCtnMediaClipViewer, its +0x2c the CGameCtnMediaClip (tracks +0x14, a
// CFastBuffer: count, data; start +0x3c and end +0x40 in s, floats). In the replay editor that clip is a copy
// (CGameCtnMediaTracker::PreviewClipCreate) with the editor's own tracks added (the car's ghost, a time track from
// -1000 to 1000 s, a camera when the clip has none). The player's clip itself is the tracker's +0xac, the tracker's
// shooter +0x408. A CGameCtnMediaTrack has its blocks at +0x1c (a CFastBuffer too).
// A block's StartGet and EndGet (s) are virtual. Read in the disassembly of both builds.
constexpr size_t kShooterViewer = 0x20;
constexpr size_t kViewerClip = 0x2c;
constexpr size_t kClipTracksBuffer = 0x14, kClipStopTime = 0x40;
constexpr size_t kTrackBlocks = 0x1c;
constexpr size_t kTrackerClip = 0xac, kTrackerShooter = 0x408;
constexpr size_t kBlockStartGet = 0x98, kBlockEndGet = 0xa4; // vtable offsets
// DoShoot's fiber context (+0x04 its state): this one means it took a step of the video and goes on next frame.
constexpr int kShootStepped = 0x13e;
constexpr size_t kVideoParamsSize = 0x3c;
// CMwCmdBufferCore::EnableFixedTickTime(enable, ms, fraction): while +0x38 or +0x3c is set,
// each Run() advances the game's clock by +0x38 ms plus +0x3c / 2^31 ms instead of the real
// time (the export sets 1 / (fps x samples per video frame)). The clock (CMwTimer at +0x70)
// keeps its time in ms at +0x78 (CMwTimer::GetTickTime). Checked in both builds.
constexpr size_t kCoreFixedMs = 0x38;
constexpr size_t kCoreFixedFraction = 0x3c;
constexpr size_t kCoreTickTime = 0x78;
// Map load (CGameCtnApp::ChallengeCreateSceneGraph): the zone gets the sea level of the
// environment's decoration, -1 when it has none.
constexpr InlineSite kWaterTileHeight = {kTileHeight, {0x55, 0x8b, 0xe9, 0xd9, 0x85, 0x08, 0x01, 0x00, 0x00}, 9, -1, "CHmsZone::WaterRenderTileHeightSet"};
// Race (re)start: the race HUD is reset. Respawn: back to the last checkpoint (or the start).
constexpr InlineSite kRaceResetSite = {kRaceReset, {0x56, 0x8b, 0xf1, 0x83, 0xbe, 0xa4, 0x01, 0x00, 0x00, 0x00}, 10, -1, "CTrackManiaRaceInterface::RaceOnReset"};
constexpr InlineSite kRespawnSite = {kRespawn, {0x53, 0x8b, 0x5c, 0x24, 0x08}, 5, -1, "CTrackManiaRace::RespawnPlayer"};
// Water blocks (Stadium pools and rivers) are terrain blocks: their surface is always here,
// 1.00 m below the ground (measured from the depth of four captures, out to 400 m: water
// 8.000, ground 9.001). The 7.94 measured before came from rays tilted by half a pixel.
constexpr float kBlockWaterY = 8.0f;
// Renders the reflection of a water plane; gets the plane equation (world space).
constexpr InlineSite kWaterPlaneSite = {kWaterPlane, {0x81, 0xec, 0xe0, 0x01, 0x00, 0x00}, 6, -1, "CVisionViewportDx9::TexRender_Water_PlaneR"};
// Map load: the map's decoration and environment (TMUF has seven; water blocks are Stadium's).
constexpr InlineSite kLoadDecorationSite = {kLoadDecoration, {0x6a, 0xff, 0x68, 0, 0, 0, 0}, 7, 3, "CGameCtnChallenge::LoadDecorationAndCollection"};
// The game sets its current map (race, replay, editor): we keep the app to find that map.
constexpr InlineSite kSetChallengeSite = {kSetChallenge, {0x6a, 0xff, 0x68, 0, 0, 0, 0}, 7, 3, "CGameCtnApp::SetChallenge"};
// The free camera (cam 7 in replays, the editor's free camera) is switched on or off. Its
// state is the int at +0x5c (the function returns at once when it doesn't change).
constexpr InlineSite kFreeCamSite = {kFreeCam, {0x8b, 0x44, 0x24, 0x04, 0x3b, 0x41, 0x5c}, 7, -1, "CGameControlCameraFree::SetIsActive"};
constexpr size_t kFreeCamActive = 0x5c;
// The camera's adaptive view distance ("ZClip" in the launcher): with +0x194 set it moves the
// far plane (+0x178) with the frame rate and +0x174 says it cuts the view. The prologue reads
// CMwCmdBufferCore::TheCoreCmdBuffer (an absolute address, at +1).
constexpr InlineSite kZClipSite = {kZClip, {0xa1, 0, 0, 0, 0, 0x8b, 0x80, 0xc0, 0x00, 0x00, 0x00}, 11, 1, "CHmsCamera::ZClipCompute"};
constexpr size_t kZClipEnabled = 0x194;
// Every draw of the 3D scene goes through one of these two, with the CPlugShader (material)
// it draws: CDx9ShaderKeeper::UpdateAndRender(shader, corpus, tree, visual) for the direct
// path, ShadeVisualForCurrentPass(SDelayedRender&) (shader at +0x10) for the sorted passes.
constexpr InlineSite kDrawShaderSite = {kDrawShader, {0x81, 0xec, 0x88, 0x01, 0x00, 0x00}, 6, -1, "CDx9ShaderKeeper::UpdateAndRender"};
constexpr InlineSite kDrawPassSite = {kDrawPass, {0x81, 0xec, 0xc8, 0x00, 0x00, 0x00}, 6, -1, "CDx9ShaderKeeper::ShadeVisualForCurrentPass"};
constexpr size_t kDelayedRenderShader = 0x10;
// Lens flares of the scene's lights, the sun's halo among them (drawn over everything in front
// of the sun): LensFlareAdd(light, position, size, testVisible, ...). A light whose GxLight
// (light +0x48 -> +0x88) answers 1 to its type (vtable +0x78) is the directional one, the sun.
// The game reads its keyboard (and pads, mouse) through DirectInput: GetDeviceState into a
// buffer, 256 bytes for the keyboard (one per DIK_ key). Not through window messages, so a
// key the menu used (Esc) has to be taken out here, or the game pauses as well.
constexpr InlineSite kReadInputSite = {kReadInput, {0x57, 0x8b, 0x7c, 0x24, 0x08}, 5, -1, "CInputPortDx8::DeviceReadHardwareCurState"};
// The game's own switch for the race / replay interface (HUD): the playground interface
// shows or hides its 2D scene (CScene2d::SetVisibleInterface). Called with the visibility the
// game wants; the photo mode answers 0 there.
// The replay editor (MediaTracker): CGameCtnMediaTracker::SetVisibleInterface(visible), what its Tab key
// (ButSwitchInterface, from OnInputEvent) calls: the editor's 2D panels (+0xc4, CScene2d::SetVisibleInterface)
// show or hide, and the clips' draw rect goes to the whole screen (hidden) or back to the tracker's
// own rectangle (+0xe0, shown): hidden, the 3D view fills the screen. +0xdc keeps the wish. The game's own
// F10 key in the editor is another action (CGameCtnEditor::SetStatus(0x13)), not this.
// The app (CTrackMania) holds its editor at +0x414 (CTrackMania::SetEditor, the same in both builds); in the
// replay editor that is the CGameCtnMediaTracker (told by its vtable).
constexpr size_t kAppEditorPointer = 0x414;
constexpr InlineSite kMediaInterfaceSite = {kMediaInterface, {0x8b, 0x44, 0x24, 0x04, 0x83, 0xec, 0x20}, 7, -1, "CGameCtnMediaTracker::SetVisibleInterface"};
constexpr InlineSite kInterfaceSetSite = {kInterfaceSet, {0x8b, 0x44, 0x24, 0x04, 0x3b, 0x41, 0x20}, 7, -1, "CGamePlaygroundInterface::InterfaceVisibleInternalSet"};
constexpr InlineSite kLensFlareSite = {kLensFlare, {0x83, 0xec, 0x48, 0x53, 0x55}, 5, -1, "CVisionViewport::LensFlareAdd"};
// Map load (also from CGameCtnDecoration::Init): the decoration jumps its day-time animation
// (sun or moon, ambient, fog, sky) to its mood's start time. A day map's lightmap holds only
// masks (sky occlusion, sun shadow); the sun's colour comes from that animation at run time.
// So with the time at midnight the game lights the map with its own night (moon), nothing is
// baked white. The map, its UID and replays are untouched: the mood's time is restored at once.
constexpr InlineSite kLoadSceneSite = {kLoadScene, {0x83, 0xec, 0x18, 0x53, 0x56, 0x8b, 0xf1, 0x8b, 0x46, 0x58}, 10, -1, "CGameCtnDecoration::LoadScene3d"};
// Every frame while driving: when the car enters a cell of the map's in-game clip triggers
// (MediaTracker: forced cameras, black screens, texts) it starts that clip. Skipped, no
// trigger clip starts; the map itself is untouched (intro and end-race clips, replays stay).
// The index of the running trigger clip is at +0x50 (-1 none).
constexpr InlineSite kClipTriggersSite = {kClipTriggers, {0x83, 0xec, 0x1c, 0x56, 0x8b, 0xf1, 0x83, 0x7e, 0x44, 0x00}, 10, -1, "CGameCtnMediaClipViewer::ClipGroupCheckTriggers"};
constexpr size_t kClipViewerTriggered = 0x50;
// The same while driving (the viewer above plays them in replays): CGameRace checks the
// player's position against the triggers every frame and starts the clip. The player keeps
// the index of the last triggered clip at +0x48 (-1 none).
constexpr InlineSite kRaceTriggersSite = {kRaceTriggers, {0x83, 0xec, 0x18, 0x53, 0x55, 0x8b, 0x6c, 0x24, 0x28}, 9, -1, "CGameRace::MediaClipCheckInGameTriggers"};
constexpr size_t kPlayerTriggered = 0x48;
// The player's car (the same function reads it there): CGamePlayer +0x28 is its CGameMobil
// (CGamePlayer::SetMobil), that one's +0x14 the CSceneMobil (the vehicle), +0x1c -1 while it
// is not in the scene. The vehicle's vtable slot 32 is GetInterpolatedLocation(sector): with
// no sector, the location of its first corpus, the one it is drawn with (between physics steps).
constexpr size_t kPlayerMobil = 0x28;
// The race's clock and checkpoint times (the Misc page's split times; Ghidra, TMNF names, the same
// offsets in TMUF: GetCurrentStandardTime, OnCheckpoint, InternalOnCheckpoint and the
// CTrackManiaPlayerInfo accessors ported over 256 bytes). CGameRace::MediaClipCheckInGameTriggers'
// `this` is the CTrackManiaRace itself (single inheritance: CTrackManiaRace's override calls it with
// its own this). The race's clock is +0x274 (ms); +0xf4 set: the times count from the lap's start.
// The player's CTrackManiaPlayerInfo is at +0x1c (it points back at the player at +0x238): the
// run's start +0x2ac (lap start +0x2b8), finished +0x33c with the final time at +0x2b0 (+0x2bc),
// checkpoints passed this run +0x334, and the race time at each checkpoint (SetTimeAndScoreAtCheckpoint:
// a CFastArray at +0x2f8, {time, score} each, time -1 = not yet).
constexpr size_t kRaceClock = 0x274;
constexpr size_t kRaceLapTimes = 0xf4;
constexpr size_t kPlayerInfo = 0x1c;
constexpr size_t kInfoPlayer = 0x238;
constexpr size_t kInfoStart = 0x2ac, kInfoLapStart = 0x2b8;
constexpr size_t kInfoFinalTime = 0x2b0, kInfoLapFinalTime = 0x2bc;
constexpr size_t kInfoFinished = 0x33c;
constexpr size_t kInfoPassed = 0x334;
constexpr size_t kInfoCheckpoints = 0x2f8;
// The race's opponent ghosts (CTrackManiaRace::Ghosts_GetBestCurrentOpponent, Ghosts_Restart: a
// CFastBuffer<CGameCtnGhost*> at +0x520); a ghost's race time at +0xe8 (CGameCtnGhost::SetRaceTime,
// -1 none) and its checkpoint times at +0x94 (SetCheckpoint: {time, score} each). Ported to TMUF over
// 256 bytes, the same offsets.
constexpr size_t kRaceGhosts = 0x520;
constexpr size_t kGhostRaceTime = 0xe8;
constexpr size_t kGhostCheckpoints = 0x94;
// The map's identifier (CGameCtnChallenge::GenerateUid writes the UID's CMwId here; the
// environment at +0xe0 and the author at +0xe4 follow).
constexpr size_t kChallengeUid = 0xdc;
constexpr size_t kGameMobilScene = 0x14;
constexpr size_t kGameMobilSceneId = 0x1c;
constexpr int kInterpolatedLocationSlot = 32;
// The car's axes in that location (a GmIso4, row-major 3x3, p' = M p + t): its columns are the
// car's x, y, z. Forward is +z: CSceneVehicleCar::VehicleFrontSpeedGet (TMNF 0x008148a0, TMUF
// 0x007bcd40) returns the z of CHmsDyna::GetLocalLinearSpeed (the world speed times the
// transposed matrix) as the car's speed in km/h. Up is y (the model's), x the side.
constexpr int kForwardColumn = 2;
// The replay editor, its video export and replays run no race (raceTriggersDetour stays silent:
// my export logs never had the car), only clip players (CGameCtnMediaClipPlayer::TracksUpdate,
// already hooked). The car their cameras show, the same in both builds (Ghidra, TMNF names,
// ported to TMUF over 256 bytes: GameMobilGetFromGhostId, GhostIdToGameMobilId,
// LocalPlayerGameMobilGet, CGameCtnMediaBlockCameraGame::Update, PlayerGameMobilIdSet,
// CGameScene::GameMobilGetFromId):
// - clip player +0x18 its context: +0x20 the CGameScene (its CGameMobils: CFastBuffer at +0x1c,
//   {count, data}; each mobil's id at +0x18), +0x28 the CGamePlayerCameraSet, whose +0x14 is the
//   id of the mobil the game cameras follow (set every frame by a game camera block from its
//   ghost: CameraGame::Update -> PlayerGameMobilIdSet).
// - clip player +0x60 the local player's CGameCtnGhost (ghost id 0; +0x90 its CGameMobil), else
//   +0x5c the local player's mobil id (-1 none); +0x98 the ghost blocks (CFastBuffer of
//   CGameCtnMediaBlockGhost, +0x30 each one's CGameCtnGhost).
constexpr size_t kClipContext = 0x18;
constexpr size_t kClipLocalMobilId = 0x5c;
constexpr size_t kClipLocalGhost = 0x60;
constexpr size_t kClipGhostBlocks = 0x98;
constexpr size_t kContextScene = 0x20;
constexpr size_t kContextCameraSet = 0x28;
constexpr size_t kSceneMobils = 0x1c;
constexpr size_t kCameraSetFollowed = 0x14;
constexpr size_t kGameMobilId = 0x18;
constexpr size_t kBlockGhost = 0x30;
constexpr size_t kGhostMobil = 0x90;
// CSceneVehicleCar (the vehicle of every car, the same layout in both builds, found by pattern):
// its SSimulationWheels are a CFastBuffer at +0x2e8 (0x2fc bytes each), each one's async ground
// contact (world, the physics state: up to a step behind the drawn car) at +0x2bc; the car's
// async world speed at +0x4b4 (m/s). The vtable slots of their getters identify the class.
constexpr size_t kVehicleWheels = 0x2e8;
constexpr size_t kWheelSize = 0x2fc;
constexpr size_t kWheelContact = 0x2bc;
constexpr size_t kVehicleAsyncSpeed = 0x4b4;
constexpr int kWheelCountSlot = 98;
constexpr int kWheelContactSlot = 101;
constexpr int kAsyncSpeedSlot = 78;
// Every jump of a weather animation to a time of day (LoadScene3d at map load, and a time
// set as a parameter later, e.g. when the race starts): 0 = midnight. Real night forces 0
// here too, or the later jump puts the map's own time back.
constexpr InlineSite kJumpTimeSite = {kJumpTime, {0x51, 0x56, 0x8b, 0xf1, 0xd9, 0x46, 0x28}, 7, -1, "CMotionManagerWeathers::JumpToTimeRemapped"};
constexpr size_t kDecorationMood = 0x60; // CGameCtnDecorationMood*
// The weather sets the scene's directional light (CMotionManagerWeathers::UpdateAsync, at every
// time jump and frame). Where its moon colour is brighter than the sun's (night) it builds the
// light's travel direction itself, a horizontal one from the time of day (A01 lit at midnight:
// (-1, 0, 0)), turns it into the light's location (GmMat3::SetDOV, then the CSceneLight's
// SetLocation) and gives the light the moon's colour (GxLight::SetBaseRGB). The same vector
// makes its specular cube. At night the map's lightmap (CHmsPackLightMap, fid parameter IsNight)
// is baked in colour at map load from that light: ambient dome, the moon with its shadows, the
// lamps; the block shaders take their light from it (PreLightGen) and add no moon of their own.
// So the direction or colour given to these two calls is the moon of the whole map: the bake,
// the glints, the car. Both calls are in the moon's branch only (the sun has its own matrix).
// The lightmap cache (ProgramData/TrackMania/Cache/*.LightMap.zip) is keyed by map, decoration
// and IsNight, not by the light: a night bake saved there would come back as it is.
// The lightmap cache of a map (CHmsPackLightMap): whether the saved one still fits, and saving
// a new one. With the moon changed the cache is neither used nor written: a saved bake of the
// game's moon would come back without the change, and a changed one would stay when it is off.
constexpr InlineSite kCacheUpToDateSite = {kCacheUpToDate, {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8}, 6, -1, "CHmsPackLightMap::CacheIsUpToDate"};
constexpr InlineSite kCacheSaveSite = {kCacheSave, {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8}, 6, -1, "CHmsPackLightMap::CacheSaveLightMap"};
// The video export's file (CVisionVideoAvi, VfW; the same code in both builds, 0x70 lower in
// TMUF). DoShoot creates it and OpenToWrite makes the .avi (Documents\TrackMania\Video). The
// viewport's RenderFrameEnd opens the video stream at the first frame (VideoStreamOpen: the
// size rounded up to 8 and written back, AVISaveOptions - the codec dialog -, a BI_RGB header
// at +0x0c of its data [this+4], the image size at +0x20 for GetImageByteSize, the frame
// counter at +0x40) and writes every finished frame (VideoStreamWrite: bottom-up BGR, 3 bytes
// a pixel, with supersampling only the averaged frame). The frame is the one DoShoot flagged
// (CHmsViewport::VideoAddCurrentFrame, +0x54c) before this render: GetRenderTargetData of the
// viewport's colour surface, then the write, then EndScene and Present - and while the stream
// is open only flagged frames are presented: the sub-frames between them never reach Present
// (docs/engine-video-export.md). DoShoot opens the sound
// (AudioStreamOpen, an SWaveFormat = WAVEFORMATEX without cbSize) and writes it in pieces
// between the frames (AudioStreamWrite, a count of blocks). Close and the destructor end it.
constexpr InlineSite kAviOpenSite = {kAviOpen, {0x56, 0x8b, 0xf1, 0x8b, 0x46, 0x04}, 6, -1, "CVisionVideoAvi::OpenToWrite"};
constexpr InlineSite kAviVideoOpenSite = {kAviVideoOpen, {0x81, 0xec, 0x0c, 0x01, 0x00, 0x00}, 6, -1, "CVisionVideoAvi::VideoStreamOpen"};
constexpr InlineSite kAviVideoWriteSite = {kAviVideoWrite, {0x8b, 0x41, 0x04, 0x83, 0x78, 0x08, 0x00}, 7, -1, "CVisionVideoAvi::VideoStreamWrite"};
constexpr InlineSite kAviAudioOpenSite = {kAviAudioOpen, {0x81, 0xec, 0xd0, 0x00, 0x00, 0x00}, 6, -1, "CVisionVideoAvi::AudioStreamOpen"};
constexpr InlineSite kAviAudioWriteSite = {kAviAudioWrite, {0x57, 0x8b, 0xf9, 0x8b, 0x47, 0x04}, 6, -1, "CVisionVideoAvi::AudioStreamWrite"};
constexpr InlineSite kAviDestroySite = {kAviDestroy, {0x56, 0x8b, 0xf1, 0x8b, 0x46, 0x04}, 6, -1, "CVisionVideoAvi::~CVisionVideoAvi"};
// The editor takes a block out of the map (every way of removing one ends here: the block and
// puzzle editors, undo, replacing a block; only the editor and the map's clip update call it).
// CasterShadows keeps the meshes it saw: a removed block would keep casting its shadow.
constexpr InlineSite kRemoveBlockSite = {kRemoveBlock, {0x6a, 0xff, 0x68, 0, 0, 0, 0}, 7, 3, "CGameCtnChallenge::RemoveBlock"};
// GxLight::SetBaseRGB(rgb), every writer of a light's colour (21 call sites in each build: the
// weather's sun and moon, CFuncLightColor, CSceneFxSuperSample::FxRender, CSceneLight::Create*,
// CPlugLight::Make*, ...). Hooked for the log only (sun diag): which one lights the end-of-race
// replay under Real night. A leaf function; its first two instructions (mov eax,[esp+4];
// fld [eax]) run unchanged in the trampoline. GxLight: +0x14 flags, +0x18 base rgb, +0x24 and
// +0x28 the intensity factors, +0x2c rgb * both (what the shaders get).
constexpr InlineSite kBaseRgbSite = {kBaseRgb, {0x8b, 0x44, 0x24, 0x04, 0xd9, 0x00}, 6, -1, "GxLight::SetBaseRGB"};
// Environment mods (resource packs): CGameCtnChallenge::GetModPackDesc(forcedMods) picks
// the mod a map loads with: the server's forced mod for the map's environment (challenge +0xe0),
// if any and the map has none or the server overrides it, else the map's own (+0x13c, what the
// map's file holds). Its callers: LoadDecorationAndCollection (the decoration's skin: every
// texture the collection loads by name comes from the zip when it has one), the load screen
// (CGameCtnLoadProgress::Start), and GetPackDescList (the map's header when it is saved, the
// network's downloads): the mod answers only inside the first two. Prologue: five pushes and
// mov edi, [esp+0x18], all position independent.
constexpr InlineSite kModPackDescSite = {kModPackDesc, {0x51, 0x53, 0x55, 0x56, 0x57, 0x8b, 0x7c, 0x24, 0x18}, 9, -1, "CGameCtnChallenge::GetModPackDesc"};
constexpr InlineSite kLoadProgressSite = {kLoadProgress, {0x6a, 0xff, 0x68, 0, 0, 0, 0}, 7, 3, "CGameCtnLoadProgress::Start"};
constexpr size_t kChallengeDecoration = 0xc4;  // SGameCtnIdentifier: id (the decoration), collection, author
constexpr size_t kChallengeCollection = 0xe0;  // CMwId of the map's environment (GetModPackDesc compares it)
constexpr size_t kChallengeMod = 0x13c;        // CSystemPackDesc*: the map's own mod (saved with the map)
constexpr size_t kAppForcedMods = 0x310;       // CGameCtnApp: SCtnForcedMods (a server's forced mods)
constexpr size_t kPackManagerPacks = 0x44;     // CFastBuffer<CSystemPackDesc*> {count, data}
constexpr size_t kPackDescName = 0x1c;         // CFastStringInt: "Skins\Stadium\Mod\X.zip" (relative)
constexpr size_t kPackDescFile = 0x48;         // CSystemFidFile*: the file on disk (0: not there)
constexpr size_t kMoodDayTime = 0x28;    // RemappedStartDayTime: 0..1 of a day, night outside (0.25, 0.75]
constexpr size_t kZClipCuts = 0x174;

using FrameBeginFn = int(__fastcall*)(void*, void*);
using CameraBeginFn = void(__fastcall*)(void*, void*, void*, void*);
using CameraEndFn = void(__fastcall*)(void*, void*, void*);
using OverlayZonesFn = void(__fastcall*)(void*, void*, void*, int);
using FrameEndFn = void(__fastcall*)(void*, void*);
using ViewMatrixFn = void(__fastcall*)(void*, void*, void*);
using ProjectionFn = void(__fastcall*)(void*, void*, void*, const void*, void*);
using ShadowsSetFn = void(__fastcall*)(void*, void*, int);

FrameBeginFn g_frameBegin = nullptr;
CameraBeginFn g_cameraBegin = nullptr;
CameraEndFn g_cameraEnd = nullptr;
OverlayZonesFn g_overlayZones = nullptr;
FrameEndFn g_frameEnd = nullptr;
ViewMatrixFn g_viewMatrix = nullptr;
ProjectionFn g_projection = nullptr;
ShadowsSetFn g_shadowsSet = nullptr;
int g_forcedShadows = -1;

Callbacks g_callbacks;
CameraInfo g_camera;
bool g_active = false;

using TracksUpdateFn = void(__fastcall*)(void*, void*, float, float);
using UpdateCamsFn = void(__fastcall*)(void*, void*);
using DoShootFn = void(__fastcall*)(void*, void*, void*);
using WaterPlaneFn = void(__fastcall*)(void*, void*, void*, void*, const float*, unsigned long, int);
WaterPlaneFn g_waterPlane = nullptr;
float g_waterPlaneEq[4] = {};
DWORD g_lastWater = 0;          // GetTickCount of the last water reflection render
using TileHeightFn = void(__fastcall*)(void*, void*, float);
using RaceResetFn = void(__fastcall*)(void*, void*);
using RespawnFn = void(__fastcall*)(void*, void*, void*, int);
using RemoveBlockFn = int(__fastcall*)(void*, void*, void*);
RaceResetFn g_raceReset = nullptr;
using LoadDecorationFn = void(__fastcall*)(void*, void*, const void*);
using IdGetStringFn = const char*(__fastcall*)(const void*, void*);
LoadDecorationFn g_loadDecoration = nullptr;
char g_environment[32] = {}; // "Stadium", "Speed", ... ("" = not known yet)
std::string g_mapComments;      // of the last map loaded
volatile LONG g_mapLoads = 0;
volatile LONG g_mapCloses = 0;  // the app let go of its map (back to the menu)
using SetChallengeFn = void(__fastcall*)(void*, void*, void*);
SetChallengeFn g_setChallenge = nullptr;
void* g_app = nullptr;          // CGameCtnApp (holds the current map)
RespawnFn g_respawn = nullptr;
RemoveBlockFn g_removeBlock = nullptr;
using ModPackDescFn = void*(__fastcall*)(void*, void*, const void*);
using LoadProgressFn = void(__fastcall*)(void*, void*, void*);
ModPackDescFn g_modPackDesc = nullptr;
LoadProgressFn g_loadProgress = nullptr;
ModPackAnswer (*g_chooseModPack)(const ModPackAsk&) = nullptr;
// Inside the load screen's start or the decoration's load (the only callers the mod answers):
// the thread and how deep (both run on the game's main thread, one inside the other never).
DWORD g_modScopeThread = 0;
int g_modScopeDepth = 0;
bool g_modScopeLoadScreen = false;
std::string g_modPackStatus;
volatile LONG g_raceResets = 0; // counters: the plugin compares them every frame
volatile LONG g_respawns = 0;
volatile LONG g_blocksRemoved = 0;
TileHeightFn g_tileHeight = nullptr;
bool g_mapLoaded = false;       // a map load was seen, so its sea level is known
float g_seaLevel = -1.0f;       // -1 = no sea
TracksUpdateFn g_tracksUpdate = nullptr;
UpdateCamsFn g_updateCams = nullptr;
DoShootFn g_doShoot = nullptr;
float g_jitter[2] = {};          // NDC offset for perspective projections (TAA)
float g_tile[4] = {1.0f, 1.0f, 0.0f, 0.0f}; // scale x, y and NDC offset x, y (hi-res photos)
float g_zoom = 1.0f;             // photo mode zoom (>= 1: the engine culls with its own, wider view)
// The camera of the shaded view: zoom and tiles only change its projection, not those of
// the reflection cameras (water planes, the cube maps of the car, which need their 90 degrees).
const void* g_mainCamera = nullptr;
bool g_loggedMainProjection = false;
// Accumulation depth of field: the eye of the main camera moves by a lens offset (metres, view
// space) and the projection is sheared so the plane at g_lensFocus stays put. One offset per
// render, from a table: by the game's own supersampling sample when the camera has it (the
// video export: CSceneFxSuperSample::FxRender writes the sample index into the CHmsCamera before
// each render, also for the sub-frames of its motion blur), else one entry per main camera
// projection in turn. count 0 = off.
constexpr int kMaxLensSamples = 128; // the game takes at most 11 x 11 samples
float g_lensXY[kMaxLensSamples][2] = {};
int g_lensCount = 0;
float g_lensFocus = 0.0f;
unsigned g_lensRenders = 0;   // main camera projections since the table was set (without game samples)
int g_lensUsed = -1;          // the entry the last main camera projection got (-1 none)
int g_gameSample[2] = {-1, 0}; // the game's sample index and count of that projection (-1: none)
bool g_loggedLens = false;
// CHmsCamera, while CSceneFxSuperSample::FxRender renders it (CHmsCamera::ZClipCompute shifts the
// render frustum by a sub-pixel from them, in both builds): +0x180 on, +0x184 / +0x188 the
// sample's column and row, +0x18c / +0x190 the columns and rows (n, n).
constexpr size_t kCameraSuperSample = 0x180;
// The matrices the engine computed last (ComputeDriverViewMatrix / ComputeDriverProjection), as
// it hands them to SetTransform, and those it had computed when a camera began. A camera drawn
// into a texture (TexRender_RenderTexture: TransformStackCameraPush, then RenderCameraBegin; the
// video export's supersampling renders every sample that way) gets its view and projection set
// on the device BEFORE its RenderCameraBegin, with the dirty bits cleared, so the plugin's
// SetTransform hook sees none within the camera. A camera drawn to the viewport
// (RenderCameraNormal) gets them lazily at its first draw (UpdateCameraAndRect), within it.
Matrix4 g_lastView{}, g_lastProjection{};
bool g_lastViewSet = false, g_lastProjectionSet = false;
Matrix4 g_beginView{}, g_beginProjection{};
bool g_beginMatrices = false;
// The cameras between their RenderCameraBegin and RenderCameraEnd, innermost last. ESWC's
// ComputeDriverProjection gets no camera: the viewport computes a camera's projection inside it
// (RenderZoneBegin 0x007dede0 -> 0x007deb70 -> 0x007e0ca0, TMNF's UpdateCameraAndRect), so the
// camera rendering then is the one it belongs to.
constexpr int kCameraDepth = 8;
const void* g_cameraStack[kCameraDepth] = {};
int g_cameraDepth = 0;
// The 2006 engine: see legacyProjectionDetour.
const void* g_legacyOutsideProjection = nullptr; // computed outside every camera, since the last begin
const void* g_legacyMainProjection = nullptr;    // the struct the main camera's projection goes into
bool g_hideOverlay = false;      // skip the game's HUD and menus (photo mode)
using FreeCamFn = void(__fastcall*)(void*, void*, int);
FreeCamFn g_freeCamSet = nullptr;
using ZClipFn = void(__fastcall*)(void*, void*, float, void*, void*);
ZClipFn g_zclip = nullptr;
bool g_fullViewDistance = false; // no adaptive view distance (photo mode)
float g_viewDistance = 0.0f;     // ViewDistance in metres, 0 off
using DrawShaderFn = void(__fastcall*)(void*, void*, void*, void*, void*, void*);
using DrawPassFn = void(__fastcall*)(void*, void*, void*);
DrawShaderFn g_drawShader = nullptr;
DrawPassFn g_drawPass = nullptr;
const void* g_currentShader = nullptr; // the material being drawn (null between draws)
uintptr_t g_currentItem = 0;           // its corpus's scene item (CHmsCorpus +0x48), 0 between draws
// dev.ini LegacyCensus as read (engine::legacyCensus, before install). The dev.ini is shared with
// Forever's TMVS: the key takes effect only through installLegacy, which copies it into the flag below
// once a 2006-engine game is recognised; every other game logs it as ignored.
// tools/check_legacy_dev_keys.py (run with every build) fails on any other use.
bool g_legacyCensusWanted = false;
bool g_legacyCensus = false;           // in effect: the 2006 engine's draw census
bool g_censusLogging = false;          // the census's draw hooks log (set by installLegacyCensus)
// LegacyMaterials (settings, engine::legacyMaterials once a frame): the 2006 engine's draws tell their
// material (materialOf). Its draw hooks are installed at the first frame it is wanted (or with the census).
volatile bool g_legacyMaterialsWanted = false;
volatile bool g_legacyDrawsWanted = false; // the minimap's Real look records the game's draws (legacyDrawHooks)
volatile bool g_legacyWetDirtRoads = true; // LegacyWetDirtRoads: dirt roads Dirt (wet, puddles), else Grass
bool g_legacyDrawHooksTried = false;
bool g_shaderCensus = false;           // log every material once (dev: finding the lamp, glass, ... materials)
using LensFlareFn = void(__fastcall*)(void*, void*, void*, const void*, float, int, float);
LensFlareFn g_lensFlare = nullptr;
bool g_hideSunFlare = false;           // a night sky replaces the sun: its halo fades out
volatile bool g_carDrawNow = false;    // inside a car's own colour draw (a Vehicles shader), Hide car on
volatile bool g_hideCars = false;      // photo mode's Hide car: the cars' draws are skipped (shader level, like the horizon)
volatile bool g_hideGameSky = false;   // a night sky replaces the game's: its painted horizon isn't drawn
volatile bool g_hideGameClouds = false; // the look has its own sky or clouds: the game's cloud sprites aren't drawn
using LoadSceneFn = void(__fastcall*)(void*, void*);
LoadSceneFn g_loadScene = nullptr;
bool (*g_wantNight)(float dayTime) = nullptr; // the plugin: light this map at midnight?
bool (*g_moonAtLoad)(float dayTime, bool litAtNight, MoonLight& moon) = nullptr; // the plugin: what the moon does on this map
using SetDovFn = void*(__fastcall*)(void*, void*, float*, int);
using SetBaseRgbFn = void*(__fastcall*)(void*, void*, const float*);
SetDovFn g_setDov = nullptr;
SetBaseRgbFn g_setBaseRgb = nullptr;
int g_moonMode = 0;                // this map: 0 the game's moon, 1 along g_moonTravel, 2 off
float g_moonTravel[3] = {};        // the light's travel direction (away from the black hole)
bool g_moonApplied = false;        // the weather reached the moon's code since the load
bool g_moonBaked = false;          // this load decided a changed moon: its lightmap is never saved
bool g_moonLogged = false;
float g_moonGameTravel[3] = {};    // the direction the game wanted (for the log)
using CacheFn = int(__fastcall*)(void*, void*);
CacheFn g_cacheUpToDate = nullptr;
CacheFn g_cacheSave = nullptr;
using AviOpenFn = int(__fastcall*)(void*, void*, const void*);
using AviVideoOpenFn = int(__fastcall*)(void*, void*, DWORD*, DWORD*, float, int);
using AviVideoWriteFn = int(__fastcall*)(void*, void*, void*);
using AviAudioOpenFn = int(__fastcall*)(void*, void*, const void*);
using AviAudioWriteFn = int(__fastcall*)(void*, void*, void*, DWORD);
using AviDestroyFn = void(__fastcall*)(void*, void*);
AviOpenFn g_aviOpen = nullptr;
AviVideoOpenFn g_aviVideoOpen = nullptr;
AviVideoWriteFn g_aviVideoWrite = nullptr;
AviAudioOpenFn g_aviAudioOpen = nullptr;
AviAudioWriteFn g_aviAudioWrite = nullptr;
AviDestroyFn g_aviDestroy = nullptr;
VideoFileHooks g_videoFile;
bool g_cacheLogged = false;
using JumpTimeFn = void(__fastcall*)(void*, void*, float);
JumpTimeFn g_jumpTime = nullptr;
int g_jumpsLogged = 0;
using ClipTriggersFn = void(__fastcall*)(void*, void*);
ClipTriggersFn g_clipTriggers = nullptr;
using RaceTriggersFn = void(__fastcall*)(void*, void*, void*, void*);
RaceTriggersFn g_raceTriggers = nullptr;
void* g_racePlayer = nullptr;                  // the player the race checked last (its car)
void* g_race = nullptr;                        // the race that checked it (CTrackManiaRace, the Misc page's split times)
DWORD g_racePlayerTick = 0;                    // when (a player of a race that ended is gone)
void* g_clipPlayer = nullptr;                  // the clip player whose tracks ran last (replay editor, export)
unsigned g_clipPlayerFrame = 0;                // in which frame (g_engineFrames)
float g_mapDayTime = -1.0f;                   // the loaded map's own time of day (-1 unknown)
bool g_nightForced = false;                   // the game lights it at midnight instead
bool g_bakedAtNight = false;                  // ... and did at load, when its lightmap was baked
bool g_bakeFromCache = false;                 // this map's lightmap came from the game's cache
bool g_cacheSaveLogged = false;
void* g_weather = nullptr;                    // this map's weather (the last to jump in time)
float g_weatherTime = -1.0f;                  // the time of day the game asked it for last
// The game loads a map (CGameCtnApp::InitChallengeDataWithLoadScreen: LoadDecorationAndCollection
// -> LoadScene3d, the weather's jumps) before SetChallenge makes it the current one
// (StartChallengeMinimal, Ghidra). The map whose decoration load set the state above, so that
// its own SetChallenge keeps it: clearing it there left every map without its time of day and
// its forced midnight (no live relight, no keepNight, the mood from the light's colour).
const void* g_loadingChallenge = nullptr;     // inside its LoadDecorationAndCollection
const void* g_sceneChallenge = nullptr;       // the map the state above belongs to
// Real night kept (keepNight): the weather's own clock (a CMotionTimerLoop at +0x1c: +0x14 mode,
// +0x18 / +0x1c its two times in ms, +0x20 the length of a day in ms, +0x28 speed) as the forced
// midnight left it, and the weather's vtable then (the object is checked before it is used again).
constexpr size_t kWeatherTimer = 0x1c;
float g_nightClock = -1.0f;
float g_nightClockAsync = -1.0f; // its other time then (each clock is compared with its own)
const void* g_weatherVtable = nullptr;
int g_nightLogged = 0;
int g_nightJumps = 0;            // keepNight's jumps back to midnight on this map (logged at the next)
DWORD g_nightJumpTick = 0;       // the last one (at most one a second)
volatile LONG g_flares[3] = {}; // lens flares since the last read: other lights, the sun, the sun hidden
using ReadInputFn = int(__cdecl*)(void*, void*, unsigned long);
ReadInputFn g_readInput = nullptr;
volatile bool g_swallowEscape = false; // the menu or photo mode took this Esc press
volatile bool g_blockKeyboard = false;  // blockGameKeyboard: a text field of ours has the keys
volatile DWORD g_hostTypingAt = 0;      // hostTyping: when Horizon's menu last had a text field focused

// The keyboard's state for the game emptied (a 256-byte DirectInput key array: the keyboard; the mouse
// and pads have other sizes and stay).
bool keyboardBlocked() {
    return g_blockKeyboard || (g_hostTypingAt && GetTickCount() - g_hostTypingAt < 250);
}
using InterfaceSetFn = void(__fastcall*)(void*, void*, int);
using MediaInterfaceFn = void(__fastcall*)(void*, void*, int);
InterfaceSetFn g_interfaceSet = nullptr;
void* g_interface = nullptr;     // the playground interface that last set its visibility
MediaInterfaceFn g_mediaInterface = nullptr;
void* g_mediaTracker = nullptr;  // the MediaTracker last used (set by its interface call or read from the app's editor)
void* g_mediaApplied = nullptr;  // the one photo mode has hidden (null: none)
int g_mediaWanted = 1;           // what the game wants for it
bool g_hideEditor = false;       // photo mode: the editor's panels stay hidden, the 3D view fills the screen
int g_interfaceWanted = 1;       // what the game wants for it
LONG g_interfaceLoads = -1;      // the map it belongs to (gone with the next one)
void* g_freeCam = nullptr;       // the free camera last switched on (null: off)
// The game's FX post-processing: CSceneFxNod::CanActive asks each effect through this slot
// whether it runs at all. Bloom and the colour filter answer with the launcher's
// "PostFxEnable" (display config +0x68).
constexpr int kFxCanActiveSlot = 32;
using FxCanActiveFn = int(__fastcall*)(void*, void*, void*);
FxCanActiveFn g_fxCanActive[2] = {};
bool g_skipGameFx = false;
DWORD g_lastCinematic = 0;      // GetTickCount of the last cinematic hook call
unsigned g_cinematicSources = 0;
DWORD g_lastNotClip = 0;         // ... of the clip viewer's cameras or the video export (not the clip player)
unsigned g_engineFrames = 0;    // RenderFrameBegin calls
void* g_shooter = nullptr;      // the video shooter whose DoShoot ran last
unsigned g_shootFrame = 0;      // and in which frame (g_engineFrames)

uintptr_t rebase(uintptr_t linkAddress) {
    static const uintptr_t s_module = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)); // the exe never moves
    return s_module - kPreferredBase + linkAddress;
}

// readable(): each VirtualQuery is a system call, and the engine reads asked it thousands of times a frame
// (the race's class walk byte by byte for auto photo mode: 17% of the game thread in my CPU profile, 2026-11-27,
// TMUF with the effects off). A region found committed and readable is kept for the rest of the frame
// (g_engineFrames), a few per thread; a page the game frees within that frame is still behind the reads' SEH.
// Counted for the perf line (readableStats).
struct ReadableRegion {
    uintptr_t from = 0, to = 0;
    unsigned frame = ~0u;
};
constexpr int kReadableRegions = 16;
thread_local ReadableRegion t_regions[kReadableRegions];
thread_local int t_nextRegion = 0;
volatile LONG g_readableQueries = 0, g_readableHits = 0;

bool readable(const void* p, size_t size) {
    const uintptr_t from = reinterpret_cast<uintptr_t>(p), to = from + size;
    if (to < from) return false;
    const unsigned frame = g_engineFrames;
    for (const ReadableRegion& r : t_regions) {
        if (r.frame == frame && from >= r.from && to <= r.to) {
            g_readableHits++;
            return true;
        }
    }
    g_readableQueries++;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
    const uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress), end = base + mbi.RegionSize;
    ReadableRegion& slot = t_regions[t_nextRegion];
    t_nextRegion = (t_nextRegion + 1) % kReadableRegions;
    slot.from = base;
    slot.to = end;
    slot.frame = frame;
    return to <= end;
}

void** vtable(const GameBuild& build) {
    return reinterpret_cast<void**>(rebase(build.viewportVTable));
}

bool verify(const GameBuild& build, const Slot& slot) {
    void** table = vtable(build);
    if (!readable(&table[slot.index], sizeof(void*))) return false;
    return reinterpret_cast<uintptr_t>(table[slot.index]) == rebase(build.slots[slot.id]);
}

template <typename Fn>
void patchEntry(void** entry, void* detour, Fn& original) {
    original = reinterpret_cast<Fn>(*entry);
    DWORD old = 0;
    VirtualProtect(entry, sizeof(void*), PAGE_READWRITE, &old);
    *entry = detour;
    VirtualProtect(entry, sizeof(void*), old, &old);
}

template <typename Fn>
void patch(const Slot& slot, void* detour, Fn& original) {
    patchEntry(&vtable(*g_build)[slot.index], detour, original);
}

// Jumps from the function's start to the detour; the trampoline runs the copied prologue
// and jumps back behind it. Returns the trampoline (the "original" to call), or null.
// The function at the site starts with the expected bytes (this executable has it there).
bool prologueMatches(const InlineSite& site) {
    const BYTE* target = reinterpret_cast<const BYTE*>(rebase(g_build->sites[site.id]));
    unsigned char expected[12];
    memcpy(expected, site.prologue, sizeof(expected));
    if (site.handlerAt >= 0) {
        const uint32_t handler = static_cast<uint32_t>(rebase(g_build->handlers[site.id]));
        memcpy(expected + site.handlerAt, &handler, sizeof(handler));
    }
    return readable(target, site.length) && memcmp(target, expected, site.length) == 0;
}

void describeCode(uintptr_t address, char* out, size_t size);

// The function starts with another mod's jump instead of the expected bytes (TMUnlimiter hooks
// CGameCtnChallenge::RemoveBlock, among others): the hooker of inlinehook.cpp chains onto it, so
// the call runs us, then them, then the function. False when the start is no jump we know.
bool chainOntoJump(const InlineSite& site, BYTE* target, void* detour, void** trampoline) {
    static inlinehook::Hook s_hooks[kSiteCount];
    BYTE head[16] = {};
    if (!readable(target, sizeof(head))) return false;
    memcpy(head, target, sizeof(head));
    const bool jump = head[0] == 0xE9 || head[0] == 0xEB || (head[0] == 0xFF && head[1] == 0x25) || (head[0] == 0x68 && head[5] == 0xC3);
    if (!jump) return false;
    inlinehook::Hook& hook = s_hooks[site.id];
    const char* why = "";
    if (!inlinehook::install(target, detour, hook, &why)) {
        TMVS_LOG("engine: %s starts with a jump (%02x %02x %02x %02x %02x %02x) that can't be chained: %s", site.name,
                 head[0], head[1], head[2], head[3], head[4], head[5], why);
        return false;
    }
    char where[96] = "?";
    describeCode(reinterpret_cast<uintptr_t>(hook.previous), where, sizeof(where));
    TMVS_LOG("engine: %s starts with another mod's jump (to %s): chained, ours runs first, then theirs", site.name, where);
    *trampoline = hook.trampoline;
    return true;
}

// The patch itself: `length` bytes at `target` (whole, position-independent instructions, at least
// 5) go into the trampoline, the start jumps to the detour.
void* jumpToDetour(BYTE* target, size_t length, void* detour) {
    BYTE* trampoline = static_cast<BYTE*>(VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!trampoline) return nullptr;
    memcpy(trampoline, target, length);
    trampoline[length] = 0xE9;
    *reinterpret_cast<int32_t*>(trampoline + length + 1) = static_cast<int32_t>((target + length) - (trampoline + length + 5));
    DWORD old = 0;
    VirtualProtect(target, length, PAGE_EXECUTE_READWRITE, &old);
    target[0] = 0xE9;
    *reinterpret_cast<int32_t*>(target + 1) = static_cast<int32_t>(static_cast<BYTE*>(detour) - (target + 5));
    for (size_t i = 5; i < length; i++) target[i] = 0x90; // nop out the rest
    VirtualProtect(target, length, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, length);
    return trampoline;
}

void* inlineHook(const InlineSite& site, void* detour) {
    BYTE* target = reinterpret_cast<BYTE*>(rebase(g_build->sites[site.id]));
    if (!prologueMatches(site)) {
        void* chained = nullptr;
        if (chainOntoJump(site, target, detour, &chained)) return chained;
        BYTE found[12] = {};
        if (readable(target, sizeof(found))) {
            memcpy(found, target, sizeof(found));
            TMVS_LOG("engine: %s does not match this executable, not hooked (found %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x, expected %02x %02x %02x %02x %02x %02x %02x%s)", site.name,
                     found[0], found[1], found[2], found[3], found[4], found[5], found[6], found[7], found[8], found[9], found[10], found[11],
                     site.prologue[0], site.prologue[1], site.prologue[2], site.prologue[3], site.prologue[4], site.prologue[5], site.prologue[6],
                     site.length > 7 ? " ..." : "");
        } else {
            TMVS_LOG("engine: %s does not match this executable, not hooked (code not readable)", site.name);
        }
        return nullptr;
    }
    return jumpToDetour(target, site.length, detour);
}

// Points one call instruction (E8 rel32) inside a function at the detour, after checking that it
// calls the function the map names there. Returns that function (the original), or null.
void* patchCall(uintptr_t site, uintptr_t callee, void* detour, const char* name) {
    BYTE* call = reinterpret_cast<BYTE*>(rebase(site));
    const uintptr_t expected = rebase(callee);
    if (!site || !readable(call, 5) || call[0] != 0xE8 ||
        reinterpret_cast<uintptr_t>(call + 5) + static_cast<uintptr_t>(*reinterpret_cast<const int32_t*>(call + 1)) != expected) {
        TMVS_LOG("engine: %s does not match this executable, not hooked", name);
        return nullptr;
    }
    DWORD old = 0;
    VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &old);
    *reinterpret_cast<int32_t*>(call + 1) = static_cast<int32_t>(static_cast<BYTE*>(detour) - (call + 5));
    VirtualProtect(call, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    return reinterpret_cast<void*>(expected);
}

// --- Sun diag (log only) ----------------------------------------------------
// Under Real night the end-of-race replay of A01 is lit by a warm directional light although
// the map's only weather stays at midnight (capture_117/118 against capture_120). Which code
// gives the light the replay draws its colour? Read-only: per "epoch" (a scene load, then every
// start of a cinematic) the sun light the lens flares see is logged next to the weather's own
// GxLight (+0xc4), at the first sun flare and again 2 s later, and the first callers of
// GxLight::SetBaseRGB (de-duplicated by return address) with the light and colour they set.
// When the epoch ends, how often each of them was called. Nothing in the game is written.
bool weatherClock(float& async, float& timed, int& mode, float& speed);
constexpr size_t kWeatherLight = 0xc4;   // GxLight* of the weather's directional light
constexpr int kSunDiagCallers = 8;       // distinct SetBaseRGB callers logged per epoch
constexpr int kSunDiagEpochsPerMap = 12; // cinematic starts logged per scene load
volatile LONG g_sunDiagBusy = 0;         // one writer at a time (the others pass untouched)
LONG g_sunDiagEpoch = 0;
int g_sunDiagEpochsThisMap = 0;
bool g_sunDiagOn = false;                // within the epochs of this map
DWORD g_sunDiagTick = 0;                 // the epoch's start
int g_sunFlareLogged = 0;                // this epoch: 0 none, 1 the first sun flare, 2 also 2 s later
const void* g_sunFlareLight = nullptr;   // the sun's GxLight as the flares saw it last
struct RgbCaller {
    uintptr_t ret;
    unsigned calls;
};
RgbCaller g_rgbCallers[kSunDiagCallers] = {};
int g_rgbCallerCount = 0;
unsigned g_rgbOtherCalls = 0;            // by callers beyond the logged ones
using BaseRgbFn = void(__fastcall*)(void*, void*, const float*);
BaseRgbFn g_baseRgb = nullptr;           // the trampoline

bool sunDiagLock() {
    return InterlockedCompareExchange(&g_sunDiagBusy, 1, 0) == 0;
}

void sunDiagUnlock() {
    InterlockedExchange(&g_sunDiagBusy, 0);
}

// A code address as Ghidra and TmForever.map name it (link time, base 0x00400000), or the
// module and offset outside the game (the mod's own moon colour call).
void describeCode(uintptr_t address, char* out, size_t size) {
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(address), &module) || !module) {
        sprintf_s(out, size, "%08x (no module)", static_cast<unsigned>(address));
        return;
    }
    if (module == GetModuleHandleW(nullptr)) {
        sprintf_s(out, size, "TmForever %08x", static_cast<unsigned>(address - reinterpret_cast<uintptr_t>(module) + kPreferredBase));
        return;
    }
    char path[MAX_PATH] = {};
    GetModuleFileNameA(module, path, MAX_PATH);
    const char* name = strrchr(path, '\\');
    sprintf_s(out, size, "%s+%x", name ? name + 1 : path, static_cast<unsigned>(address - reinterpret_cast<uintptr_t>(module)));
}

// A GxLight as text: flags, base rgb, the two intensity factors, rgb * both.
void describeLight(const void* light, char* out, size_t size) {
    __try {
        const BYTE* l = static_cast<const BYTE*>(light);
        if (!l || !readable(l, 0x38)) {
            sprintf_s(out, size, "gx %p (unreadable)", light);
            return;
        }
        const float* f = reinterpret_cast<const float*>(l);
        sprintf_s(out, size, "gx %p flags 0x%x rgb %.3f %.3f %.3f int %.3f x %.3f final %.3f %.3f %.3f", light,
                  *reinterpret_cast<const unsigned*>(l + 0x14), f[0x18 / 4], f[0x1c / 4], f[0x20 / 4], f[0x24 / 4], f[0x28 / 4],
                  f[0x2c / 4], f[0x30 / 4], f[0x34 / 4]);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        sprintf_s(out, size, "gx %p (fault)", light);
    }
}

const void* weatherLight() {
    __try {
        const BYTE* weather = static_cast<const BYTE*>(g_weather);
        if (!weather || !readable(weather + kWeatherLight, sizeof(void*))) return nullptr;
        return *reinterpret_cast<const void* const*>(weather + kWeatherLight);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// How often the logged callers were called in the epoch that ends (one line).
void reportRgbCallers() {
    if (!g_baseRgb || (g_rgbCallerCount == 0 && g_rgbOtherCalls == 0)) return;
    char line[768] = {};
    size_t used = 0;
    for (int i = 0; i < g_rgbCallerCount && used < sizeof(line) - 64; i++) {
        char where[96];
        describeCode(g_rgbCallers[i].ret, where, sizeof(where));
        const int n = sprintf_s(line + used, sizeof(line) - used, "%s%s x%u", i ? ", " : "", where, g_rgbCallers[i].calls);
        if (n > 0) used += static_cast<size_t>(n);
    }
    TMVS_LOG("engine: sun diag: epoch %ld SetBaseRGB calls: %s; others x%u", g_sunDiagEpoch, line, g_rgbOtherCalls);
}

// A new epoch: a scene load (map: true) or the start of a cinematic.
void sunDiagEpoch(bool map, unsigned source) {
    if (!map && (!g_sunDiagOn || g_sunDiagEpochsThisMap >= kSunDiagEpochsPerMap)) return;
    int tries = 0;
    while (!sunDiagLock()) {
        if (++tries > 100) return; // another thread is stuck in its log line: this epoch goes unlogged
        Sleep(0);
    }
    reportRgbCallers();
    g_sunDiagEpoch++;
    g_sunDiagEpochsThisMap = map ? 0 : g_sunDiagEpochsThisMap + 1;
    g_sunDiagOn = true;
    g_sunDiagTick = GetTickCount();
    g_sunFlareLogged = 0;
    g_rgbCallerCount = 0;
    g_rgbOtherCalls = 0;
    TMVS_LOG("engine: sun diag: epoch %ld: %s", g_sunDiagEpoch, map ? "scene load" : source == 1 ? "cinematic on (clip player)" : source == 2 ? "cinematic on (clip viewer)" : "cinematic on (video export)");
    sunDiagUnlock();
}

// The lens flares' sun light (and the weather's) at the first sun flare of an epoch and 2 s later.
void sunDiagFlare(const void* corpusLight) {
    if (!g_sunDiagOn || g_sunFlareLogged >= 2) return;
    const DWORD age = GetTickCount() - g_sunDiagTick;
    if (g_sunFlareLogged == 1 && age < 2000) return;
    if (!sunDiagLock()) return;
    if (g_sunFlareLogged >= 2) {
        sunDiagUnlock();
        return;
    }
    const char* when = g_sunFlareLogged == 0 ? "first sun flare" : "+2 s";
    g_sunFlareLogged++;
    const void* item = nullptr;
    const void* light = nullptr;
    __try {
        item = *reinterpret_cast<const void* const*>(static_cast<const BYTE*>(corpusLight) + 0x48);
        light = item ? *reinterpret_cast<const void* const*>(static_cast<const BYTE*>(item) + 0x88) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    g_sunFlareLight = light;
    const void* weatherGx = weatherLight();
    char sun[192], weather[192];
    describeLight(light, sun, sizeof(sun));
    if (weatherGx) describeLight(weatherGx, weather, sizeof(weather));
    else strcpy_s(weather, "gx none");
    float async = -1.0f, timed = -1.0f, speed = 0.0f;
    int mode = 0;
    const bool clock = g_weatherVtable && weatherClock(async, timed, mode, speed);
    TMVS_LOG("engine: sun diag: epoch %ld %s (%u ms, cinematic %d): flare light %p item %p %s", g_sunDiagEpoch, when, age, cinematicActive() ? 1 : 0,
             corpusLight, item, sun);
    TMVS_LOG("engine: sun diag: epoch %ld %s: weather %p %s, clock %.3f/%.3f%s; %s", g_sunDiagEpoch, when, g_weather, weather, timed, async,
             clock ? "" : " (not known)", light && light == weatherGx ? "SAME light" : "DIFFERENT lights");
    sunDiagUnlock();
}

// Who sets a light's colour: the first distinct callers of the epoch, then only counted.
void sunDiagBaseRgb(uintptr_t ret, const void* light, const float* rgb) {
    if (!g_sunDiagOn || !sunDiagLock()) return;
    for (int i = 0; i < g_rgbCallerCount; i++) {
        if (g_rgbCallers[i].ret == ret) {
            g_rgbCallers[i].calls++;
            sunDiagUnlock();
            return;
        }
    }
    if (g_rgbCallerCount >= kSunDiagCallers) {
        g_rgbOtherCalls++;
        sunDiagUnlock();
        return;
    }
    g_rgbCallers[g_rgbCallerCount++] = {ret, 1};
    char where[96];
    describeCode(ret, where, sizeof(where));
    float c[3] = {-1.0f, -1.0f, -1.0f};
    __try {
        if (rgb && readable(rgb, sizeof(c))) memcpy(c, rgb, sizeof(c));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    const void* weatherGx = weatherLight();
    TMVS_LOG("engine: sun diag: epoch %ld SetBaseRGB from %s: gx %p rgb %.3f %.3f %.3f%s%s", g_sunDiagEpoch, where, light, c[0], c[1], c[2],
             light && light == weatherGx ? " (the weather's light)" : "", light && light == g_sunFlareLight ? " (the flares' sun)" : "");
    sunDiagUnlock();
}

void __fastcall baseRgbDetour(void* light, void* edx, const float* rgb) {
    sunDiagBaseRgb(reinterpret_cast<uintptr_t>(_ReturnAddress()), light, rgb);
    g_baseRgb(light, edx, rgb);
}

void markCinematic(unsigned source) {
    const DWORD now = GetTickCount();
    if (g_lastCinematic == 0 || now - g_lastCinematic >= 500) sunDiagEpoch(false, source);
    g_lastCinematic = now;
    g_cinematicSources |= source;
    if (source != 1) g_lastNotClip = g_lastCinematic;
}

void __fastcall tracksUpdateDetour(void* self, void* edx, float time, float delta) {
    markCinematic(1);
    g_clipPlayer = self; // the car its cameras show (carPose)
    g_clipPlayerFrame = g_engineFrames;
    g_tracksUpdate(self, edx, time, delta);
}

void __fastcall updateCamsDetour(void* self, void* edx) {
    markCinematic(2);
    g_updateCams(self, edx);
}

// Whether DoShoot's fiber stands between two steps of the video (not its dialog, the sound pass or the end).
bool shootStepped(const void* fiber) {
    __try {
        if (!fiber || !readable(fiber, sizeof(void*))) return false;
        const BYTE* context = *static_cast<const BYTE* const*>(fiber);
        if (!context || reinterpret_cast<intptr_t>(context) == -1 || !readable(context, 8)) return false; // not begun, finished
        return *reinterpret_cast<const int*>(context + 4) == kShootStepped;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Whether DoShoot is done with this fiber (the game writes -1 over its context).
bool shootFinished(const void* fiber) {
    return fiber && readable(fiber, sizeof(void*)) && *static_cast<const intptr_t*>(fiber) == -1;
}

void exportBegan(void* shooter); // logs the clip's start and end, gives an endless clip its end (below, by raceKind)
void stopExportWind();           // after the export: ends the game's wind sound, which nothing else would (below)
void exportSoundsTick();         // logs the game's sounds once more, 2 s after the export (below)

// Runs once per frame while the export shoots (a fiber that is resumed every frame).
void __fastcall doShootDetour(void* self, void* edx, void* fiber) {
    markCinematic(4);
    g_shooter = self;
    g_shootFrame = g_engineFrames;
    const bool stepping = shootStepped(fiber), finished = shootFinished(fiber);
    g_doShoot(self, edx, fiber);
    if (!finished && shootFinished(fiber)) stopExportWind();
    // The call that took the video's first step also set the clip's start and end. The end is first compared in
    // the next call (also with sub-frames, where a step is one sample), and by the sound pass after the frames.
    if (!stepping && shootStepped(fiber)) exportBegan(self);
}

// --- The video export's file ------------------------------------------------

// The game rounds the frame size up to this (TMNF 8; the 2006 engine's VideoOpen 16): the size
// handed back must be the one the game's own open would have made.
DWORD g_aviAlign = 8;

BYTE* aviData(void* self) {
    BYTE* const* data = reinterpret_cast<BYTE* const*>(static_cast<BYTE*>(self) + 4);
    return readable(data, sizeof(void*)) && *data && readable(*data, 0x64) ? *data : nullptr;
}

int __fastcall aviOpenDetour(void* self, void* edx, const void* name) {
    const int ok = g_aviOpen(self, edx, name);
    // CFastStringInt: +0 length, +4 the text.
    const wchar_t* const* text = reinterpret_cast<const wchar_t* const*>(static_cast<const BYTE*>(name) + 4);
    if (g_videoFile.opened && readable(text, sizeof(void*)) && *text && readable(*text, sizeof(wchar_t))) g_videoFile.opened(self, *text, ok != 0);
    return ok;
}

// The mod writes the video itself: the game's stream stays closed (no codec dialog), but its
// data looks as after a successful open (the frame buffer is sized from the image size).
int __fastcall aviVideoOpenDetour(void* self, void* edx, DWORD* width, DWORD* height, float fps, int alpha) {
    BYTE* data = aviData(self);
    if (g_videoFile.videoOpen && data && width && height) {
        const DWORD a = g_aviAlign, w = (*width + a - 1) / a * a, h = (*height + a - 1) / a * a, bpp = alpha ? 4 : 3;
        if (g_videoFile.videoOpen(self, static_cast<int>(w), static_cast<int>(h), fps, static_cast<int>(bpp))) {
            *width = w;
            *height = h;
            BITMAPINFOHEADER header{};
            header.biSize = sizeof(header);
            header.biWidth = static_cast<LONG>(w);
            header.biHeight = static_cast<LONG>(h);
            header.biPlanes = 1;
            header.biBitCount = static_cast<WORD>(bpp * 8);
            header.biCompression = BI_RGB;
            header.biSizeImage = w * h * bpp;
            memcpy(data + 0x0c, &header, sizeof(header));
            *reinterpret_cast<DWORD*>(data + 0x40) = 0;
            return 1;
        }
    }
    return g_aviVideoOpen(self, edx, width, height, fps, alpha);
}

int __fastcall aviVideoWriteDetour(void* self, void* edx, void* image) {
    if (g_videoFile.videoFrame && image && g_videoFile.videoFrame(self, image)) {
        if (BYTE* data = aviData(self)) ++*reinterpret_cast<DWORD*>(data + 0x40);
        return 1;
    }
    // the game's AVI (its codec): the image as the stream's header describes it (VideoOpen wrote it, +0x0c)
    if (g_videoFile.gameImage && image) {
        if (const BYTE* data = aviData(self)) {
            const BITMAPINFOHEADER* h = reinterpret_cast<const BITMAPINFOHEADER*>(data + 0x0c);
            const int w = h->biWidth, rows = h->biHeight < 0 ? -h->biHeight : h->biHeight, bpp = h->biBitCount / 8;
            if (h->biSize == sizeof(BITMAPINFOHEADER) && w >= 16 && w <= 16384 && rows >= 16 && rows <= 16384 && (bpp == 3 || bpp == 4) &&
                readable(image, static_cast<size_t>(w) * rows * bpp))
                g_videoFile.gameImage(image, w, rows, bpp);
        }
    }
    return g_aviVideoWrite(self, edx, image);
}

int __fastcall aviAudioOpenDetour(void* self, void* edx, const void* format) {
    const int ok = g_aviAudioOpen(self, edx, format);
    if (g_videoFile.audioOpen && format && readable(format, 16)) g_videoFile.audioOpen(self, format);
    return ok;
}

int __fastcall aviAudioWriteDetour(void* self, void* edx, void* data, DWORD blocks) {
    const int ok = g_aviAudioWrite(self, edx, data, blocks);
    if (g_videoFile.audioData && data) g_videoFile.audioData(self, data, blocks);
    return ok;
}

void __fastcall aviDestroyDetour(void* self, void* edx) {
    g_aviDestroy(self, edx); // closes the .avi if it is still open
    if (g_videoFile.closed) g_videoFile.closed(self);
}

// The game draws the reflection of each visible water plane: that plane is where its water is.
void __fastcall waterPlaneDetour(void* self, void* edx, void* bitmap, void* render, const float* plane, unsigned long flags, int mode) {
    if (plane && readable(plane, sizeof(float) * 4)) {
        memcpy(g_waterPlaneEq, plane, sizeof(g_waterPlaneEq));
        g_lastWater = GetTickCount();
    }
    g_waterPlane(self, edx, bitmap, render, plane, flags, mode);
}

// Water height from a plane (a x + b y + c z + d = 0); false unless it is level.
bool levelPlaneHeight(const float* p, float& y) {
    const float len = sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
    if (len < 1e-6f || fabsf(p[1]) / len < 0.99f) return false;
    y = -p[3] / p[1];
    return y > -5000.0f && y < 5000.0f;
}

void __fastcall raceResetDetour(void* self, void* edx) {
    InterlockedIncrement(&g_raceResets);
    g_raceReset(self, edx);
}

void __fastcall freeCamDetour(void* self, void* edx, int active) {
    if (active) g_freeCam = self;
    else if (self == g_freeCam) g_freeCam = nullptr;
    g_freeCamSet(self, edx, active);
}

int __fastcall bloomCanActiveDetour(void* self, void* edx, void* camera) {
    return g_skipGameFx ? 0 : g_fxCanActive[0](self, edx, camera);
}

int __fastcall colorsCanActiveDetour(void* self, void* edx, void* camera) {
    if (g_skipGameFx) return 0;
    const int active = g_fxCanActive[1](self, edx, camera);
    // The 2006 engine: whether its maps use the filter at all (DisableGameFX does nothing otherwise).
    static bool s_seen = false;
    if (active && g_legacy && !s_seen) {
        s_seen = true;
        TMVS_LOG("engine: the game's colour filter (CSceneFxColors) is on for a camera (DisableGameFX skips it)");
    }
    return active;
}

// Replaces one virtual function of an FX class, after checking the slot holds the function
// the map names (another build or a patched game: left alone).
void patchFx(int which, void* detour) {
    void** entry = reinterpret_cast<void**>(rebase(g_build->fxVTables[which])) + kFxCanActiveSlot;
    if (!readable(entry, sizeof(void*)) || reinterpret_cast<uintptr_t>(*entry) != rebase(g_build->fxCanActive[which])) {
        TMVS_LOG("engine: FX vtable %d does not match this executable, not hooked", which);
        return;
    }
    g_fxCanActive[which] = reinterpret_cast<FxCanActiveFn>(*entry);
    DWORD old = 0;
    VirtualProtect(entry, sizeof(void*), PAGE_READWRITE, &old);
    *entry = detour;
    VirtualProtect(entry, sizeof(void*), old, &old);
}

// Full view distance: the adaptive cut is skipped for this camera and frame, and comes back
// on its own afterwards (its state is untouched).
// ViewDistance: the same function's cut, at a fixed distance. CHmsCamera::ZClipCompute (TMNF 0x0053fc80):
// with +0x194 off it skips the adaptation; with +0x174 set it takes min(+0x178, the camera's far x 0.99)
// as the far plane of the render frustum (GmFrustum::SetFarZ), which the zones and their blocks are
// culled against. Only the main camera (reflections and shadow maps keep theirs); the game's own state is
// put back after the call, so the launcher's ZClip keeps adapting as before.
constexpr size_t kZClipFar = 0x178;
constexpr size_t kCameraFarBase = 0x130;   // the camera's far (+0x124 added when +0x118 is set)

// The camera's members ZClipCompute uses: Forever's, or the 2006 engine's (the same code, ESWC 0x00434b90,
// Sunrise 0x004a4a20, Original 0x004a4a60: adapt +0x1ac, cut +0x18c, cut distance +0x190, far +0x144 with
// +0x138 added when +0x12c is set; the frustum copied from +0x12c, the cut applied at ESWC 0x00434d8d).
struct ZClipLayout {
    size_t enabled, cuts, farZ, farBase, rangeSet, rangeAdd;
};
constexpr ZClipLayout kForeverZClip = {kZClipEnabled, kZClipCuts, kZClipFar, kCameraFarBase, 0x118, 0x124};
constexpr ZClipLayout kLegacyZClip = {0x1ac, 0x18c, 0x190, 0x144, 0x12c, 0x138};
const ZClipLayout* g_zclipLayout = &kForeverZClip;

void zclipLimited(void* self, void* edx, float speed, void* frustum, void* rect) {
    const ZClipLayout& z = *g_zclipLayout;
    BYTE* camera = static_cast<BYTE*>(self);
    int* enabled = reinterpret_cast<int*>(camera + z.enabled);
    int* cuts = reinterpret_cast<int*>(camera + z.cuts);
    float* farZ = reinterpret_cast<float*>(camera + z.farZ);
    const int wasEnabled = *enabled, wasCutting = *cuts;
    const float wasFar = *farZ;
    const float limit = wasCutting && wasFar > 0.0f ? std::min(wasFar, g_viewDistance) : g_viewDistance;
    static int s_logged = 0;
    static float s_last = -1.0f;
    if (limit != s_last && s_logged < 10) {
        s_logged++;
        s_last = limit;
        float own = *reinterpret_cast<const float*>(camera + z.farBase);
        if (*reinterpret_cast<const int*>(camera + z.rangeSet)) own += *reinterpret_cast<const float*>(camera + z.rangeAdd);
        TMVS_LOG("engine: view distance %.0f m (the game's own far plane %.0f m%s)", limit, own,
                 own <= limit ? ": nothing to cut" : "");
    }
    *enabled = 0;
    *cuts = 1;
    *farZ = limit;
    g_zclip(self, edx, speed, frustum, rect);
    *enabled = wasEnabled;
    *cuts = wasCutting;
    *farZ = wasFar;
}

void __fastcall zclipDetour(void* self, void* edx, float speed, void* frustum, void* rect) {
    if (!g_fullViewDistance) {
        if (g_viewDistance > 0.0f && self && self == g_mainCamera) {
            zclipLimited(self, edx, speed, frustum, rect);
            return;
        }
        g_zclip(self, edx, speed, frustum, rect);
        return;
    }
    const ZClipLayout& z = *g_zclipLayout;
    int* enabled = reinterpret_cast<int*>(static_cast<BYTE*>(self) + z.enabled);
    int* cuts = reinterpret_cast<int*>(static_cast<BYTE*>(self) + z.cuts);
    const int wasEnabled = *enabled, wasCutting = *cuts;
    *enabled = 0;
    *cuts = 0;
    g_zclip(self, edx, speed, frustum, rect);
    *enabled = wasEnabled;
    *cuts = wasCutting;
}

bool nodFilePath(const void* nod, wchar_t* out, size_t size);

// What a game material is, from its shader file (one look per shader and map: the engine
// reuses the memory of freed shaders).
//   TSelfI ...                       self-illuminated: lamps, light panels, screens (not the additive
//                                    TAdd glows: they are drawn over whole blocks)
//   Vehicles\...RearLights           the cars' rear lights (lights)
//   Vehicles\Particle..., WheelMarks smoke, chunks, tyre marks: not the car
//   Vehicles\...Glass               car windows
//   Vehicles\...                    the cars
//   Grass ...                        grass
//   Soil ...                         the terrain's dirt (Stadium: SoilGen21, SoilFix, SoilFixToGen21:
//                                    the dirt ground, platforms and dirt roads)
//   ...Sea... / ...Water...          the sea and other engine water (not in the menus)
Material classify(const wchar_t* path) {
    const wchar_t* file = wcsrchr(path, L'\\');
    file = file ? file + 1 : path;
    if (wcsstr(path, L"\\Menu")) return Material::Other; // the menu's planet and sea
    if (!_wcsnicmp(file, L"TSelfI", 6)) return Material::Light;
    if (wcsstr(path, L"Vehicles\\") || wcsstr(path, L"Vehicles/")) {
        if (wcsstr(file, L"Light")) return Material::Light;
        if (!_wcsnicmp(file, L"Particle", 8) || !_wcsnicmp(file, L"WheelMarks", 10)) return Material::Other;
        return wcsstr(file, L"Glass") ? Material::Glass : Material::Car;
    }
    if (!_wcsnicmp(file, L"Grass", 5)) return Material::Grass;
    if (!_wcsnicmp(file, L"Soil", 4)) return Material::Dirt;
    const wchar_t* sea = wcsstr(file, L"Sea");
    if ((sea && sea[3] != L't') || wcsstr(file, L"Water")) return Material::Water; // not "Seat..."
    return Material::Other;
}

// The textures a material draws with. Every block material is its own copy of a shared shader
// file (CPlugMaterial::DuplicateShaderFromMaterialModel: "TDiff_Spec_Nrm ... .Shader.Gbx?113")
// with the material's own bitmaps put in: CPlugShaderApply's texture list (AddTextureApply: +0x94
// the count, +0x98 the CPlugBitmapApply*), each holding its CPlugBitmap at +0x1c
// (CPlugBitmapSampler::SetBitmap). The same offsets in both builds; only a CPlugShaderApply (its
// vtable, from the build's table) is read. Returns the number of bitmaps, -1 for another class.
constexpr size_t kShaderTextureCount = 0x94;
constexpr size_t kShaderTextures = 0x98;
constexpr size_t kSamplerBitmap = 0x1c;
int shaderBitmaps(const void* shader, const void** out, int max) {
    if (!g_build || !g_build->shaderApplyVTable) return -1;
    __try {
        const BYTE* s = static_cast<const BYTE*>(shader);
        if (*reinterpret_cast<const uintptr_t*>(s) != rebase(g_build->shaderApplyVTable)) return -1;
        const uint32_t count = *reinterpret_cast<const uint32_t*>(s + kShaderTextureCount);
        const BYTE* const* list = *reinterpret_cast<const BYTE* const* const*>(s + kShaderTextures);
        if (count > 64 || (count && !list)) return 0;
        int n = 0;
        for (uint32_t i = 0; i < count && n < max; i++) {
            const void* bitmap = list[i] ? *reinterpret_cast<const void* const*>(list[i] + kSamplerBitmap) : nullptr;
            if (bitmap) out[n++] = bitmap;
        }
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// The neon strips: plain block material to the game (TDiff_Spec_Nrm, lit like the road, nothing
// added on top: the same class and shader file as the lane paint and the start banner's letters),
// their blue is painted into the textures of two Stadium materials: the road borders' walls
// (StadiumRoadBorderD, the one texture with its own night and sunset versions in Moods\) and the
// curbs (StadiumRoadCircuitBorderD). The material decides, not the colour: a blue floor or a blue
// letter is no strip however bright it is. Within the material its colour still tells the blue
// strip from the grey and orange of the same texture.
bool neonTexture(const wchar_t* path) {
    const wchar_t* file = wcsrchr(path, L'\\');
    const wchar_t* slash = wcsrchr(path, L'/');
    if (slash > file) file = slash;
    file = file ? file + 1 : path;
    return !_wcsnicmp(file, L"StadiumRoadBorder", 17) || !_wcsnicmp(file, L"StadiumRoadCircuitBorder", 24);
}

volatile bool g_textureNames = false; // a material's texture had a file name (neon by material works)

uintptr_t vtableOf(const void* nod) {
    __try {
        return *static_cast<const uintptr_t*>(nod);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// Whether a material draws with a neon strip texture. Logs each neon texture once per map
// ("engine: neon material ..."), and once when the textures can't be read.
bool neonMaterial(const void* shader) {
    const void* bitmaps[16] = {};
    const int n = shaderBitmaps(shader, bitmaps, 16);
    static bool s_loggedClass = false;
    if (n < 0 && !s_loggedClass && g_build && g_build->shaderApplyVTable) {
        s_loggedClass = true;
        TMVS_LOG("engine: material %p is no CPlugShaderApply (vtable %08x), its textures are not read", shader, static_cast<unsigned>(vtableOf(shader)));
    }
    static std::vector<std::wstring> s_logged;
    static LONG s_loggedLoads = -1;
    if (s_loggedLoads != g_mapLoads) {
        s_logged.clear();
        s_loggedLoads = g_mapLoads;
    }
    bool neon = false;
    for (int i = 0; i < n; i++) {
        wchar_t path[512] = {};
        if (!nodFilePath(bitmaps[i], path, 512)) continue;
        if (!g_textureNames) {
            g_textureNames = true;
            TMVS_LOG("engine: materials' textures readable (%ls), neon strips by their material", path);
        }
        if (!neonTexture(path)) continue;
        neon = true;
        if (s_logged.size() < 32 && std::find(s_logged.begin(), s_logged.end(), path) == s_logged.end()) {
            s_logged.push_back(path);
            TMVS_LOG("engine: neon material %p: %ls", shader, path);
        }
    }
    return neon;
}

// The caches below keep one answer per material address and map. The engine reuses the memory
// of freed materials, and not every reload is a map load the mod sees: back from the replay
// editor on an online map, the dirt's Soil copies sat where Grass and block copies had been
// and kept their classes (capture_147: half the dirt "other", a dirt road "grass", so the
// dry track's reflection mirrored the barriers in it). So every answer keeps the material's
// stamp, its file node (CMwNod +8, what CSystemEngine::GetFidFile reads) and its first texture,
// and is looked up again when that changed. Plain reads, cheap enough for every draw. A
// material whose stamp keeps changing (a texture swapped while it draws) keeps its answer
// after a few looks: each look leaves a path string with the game's allocator.
struct MaterialStamp {
    const void* fid = nullptr;
    const void* bitmap = nullptr;
    bool operator==(const MaterialStamp& o) const { return fid == o.fid && bitmap == o.bitmap; }
};
constexpr int kMaxRelooks = 4;
const void* nodFidField(const void* nod) {
    __try {
        return *reinterpret_cast<const void* const*>(static_cast<const BYTE*>(nod) + 8);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}
MaterialStamp materialStamp(const void* shader) {
    MaterialStamp stamp;
    stamp.fid = nodFidField(shader);
    const void* bitmaps[1] = {};
    if (shaderBitmaps(shader, bitmaps, 1) > 0) stamp.bitmap = bitmaps[0];
    return stamp;
}
template <typename T>
struct StampedCache {
    struct Entry {
        MaterialStamp stamp;
        T value;
        int looks;
    };
    std::unordered_map<const void*, Entry> known;
    LONG loads = -1;
    // The answer still valid for this material, or null (then look it up and put() it).
    const T* find(const void* shader, const MaterialStamp& stamp) {
        if (loads != g_mapLoads) {
            known.clear();
            loads = g_mapLoads;
        }
        const auto it = known.find(shader);
        if (it == known.end()) return nullptr;
        if (!(it->second.stamp == stamp) && it->second.looks < kMaxRelooks) return nullptr;
        return &it->second.value;
    }
    const T& put(const void* shader, const MaterialStamp& stamp, const T& value) {
        const auto it = known.find(shader);
        if (it != known.end()) {
            it->second = Entry{stamp, value, it->second.looks + 1};
            return it->second.value;
        }
        if (known.size() >= 8192) known.clear();
        return known.emplace(shader, Entry{stamp, value, 1}).first->second.value;
    }
};

// The file names of a material's textures, "; " between them (F12's capture_NNN.mat).
bool textureFiles(const void* shader, wchar_t* out, size_t size) {
    const void* bitmaps[16] = {};
    const int n = shaderBitmaps(shader, bitmaps, 16);
    size_t used = 0;
    out[0] = L'\0';
    for (int i = 0; i < n; i++) {
        wchar_t path[512] = {};
        if (!nodFilePath(bitmaps[i], path, 512)) continue;
        const size_t length = wcslen(path);
        if (used + length + 3 >= size) break;
        if (used) {
            wcscpy_s(out + used, size - used, L"; ");
            used += 2;
        }
        wcscpy_s(out + used, size - used, path);
        used += length;
    }
    return used > 0;
}

// The colour map among a material's textures: by its file, as the game's texture names go
// ("StadiumRoadBorderD": D the colour, N the normal map, S the specular map, L the lightmap; my
// material captures name no other kind). The grass has no D: StadiumGrass1, StadiumGrass2. The
// Direct3D texture is the one CDx9StateBlock::Apply hands to SetTexture (device vtable +0x104)
// for a stage: CPlugBitmap +0x14 its CDx9TextureKeeper, that +0xc the IDirect3DBaseTexture9
// (TMNF 0x00980740, TMUF 0x00980440: the same offsets in both). Null while the keeper isn't made.
constexpr size_t kBitmapKeeper = 0x14;
constexpr size_t kKeeperTexture = 0xc;
// One look per material and map (the file names come through the game's fid calls).
struct DiffuseOf {
    const void* bitmap;
    std::wstring file;
};
const void* findDiffuse(const void* shader, wchar_t* file, size_t size);
const void* diffuseBitmap(const void* shader, wchar_t* file, size_t size) {
    static StampedCache<DiffuseOf> cache;
    const MaterialStamp stamp = materialStamp(shader);
    const DiffuseOf* known = cache.find(shader, stamp);
    if (!known) {
        wchar_t name[96] = {};
        const void* bitmap = findDiffuse(shader, name, 96);
        known = &cache.put(shader, stamp, DiffuseOf{bitmap, name});
    }
    if (file && size) wcsncpy_s(file, size, known->file.c_str(), _TRUNCATE);
    return known->bitmap;
}
const void* findDiffuse(const void* shader, wchar_t* file, size_t size) {
    const void* bitmaps[16] = {};
    const int n = shaderBitmaps(shader, bitmaps, 16);
    const void* best = nullptr;
    int bestRank = 0;
    for (int i = 0; i < n; i++) {
        wchar_t path[512] = {};
        if (!nodFilePath(bitmaps[i], path, 512)) continue;
        const wchar_t* name = wcsrchr(path, L'\\');
        name = name ? name + 1 : path;
        const wchar_t* dot = wcschr(name, L'.');
        const size_t length = dot ? static_cast<size_t>(dot - name) : wcslen(name);
        int rank = 0;
        if (length > 1 && name[length - 1] == L'D') rank = 2;
        else if (length > 12 && !_wcsnicmp(name, L"StadiumGrass", 12) && iswdigit(name[12])) rank = 1;
        if (rank > bestRank) {
            bestRank = rank;
            best = bitmaps[i];
            if (file && size) {
                const size_t keep = length < size - 1 ? length : size - 1;
                wmemcpy(file, name, keep);
                file[keep] = L'\0';
            }
        }
    }
    return best;
}

Material legacyMaterialOf(const void* shader); // the 2006 engine (below, with its census)

// Stadium's detail grass: blades a hand high around the camera, drawn alpha-tested with the shared
// "VDep Fence" shader and StadiumGrassFenceD (my capture 311: 18% of the image, 110 draws). As grass:
// the effects treat it as the ground it stands on (no ambient occlusion and sun shadows of blade on
// blade: a dark octagon around the camera, captures 324/325) and it isn't kept for the caster maps.
// Other fences drawn with that shader (not grass textures) stay Other.
bool detailGrassMaterial(const wchar_t* path, const void* shader) {
    const wchar_t* file = wcsrchr(path, L'\\');
    file = file ? file + 1 : path;
    if (_wcsnicmp(file, L"VDep", 4)) return false;
    wchar_t textures[1024] = {};
    if (!textureFiles(shader, textures, 1024)) return false;
    for (wchar_t* c = textures; *c; c++) *c = static_cast<wchar_t>(towlower(*c));
    return wcsstr(textures, L"grassfence") != nullptr;
}

Material materialOf(const void* shader) {
    if (g_legacy) return legacyMaterialOf(shader);
    static StampedCache<Material> cache;
    if (!shader) return Material::Other;
    const MaterialStamp stamp = materialStamp(shader);
    if (const Material* known = cache.find(shader, stamp)) return *known;
    wchar_t path[512] = {};
    const bool named = nodFilePath(shader, path, 512);
    Material m = named ? classify(path) : Material::Other;
    if (m == Material::Other && neonMaterial(shader)) m = Material::Neon;
    if (m == Material::Other && named && detailGrassMaterial(path, shader)) m = Material::Grass;
    return cache.put(shader, stamp, m);
}

// Booster pads (my captures 392/393, "47 - Weooo 4 down" at night): the TurboRoulette pads are
// TDiff_Spec_Nrm TLight CSpecSoft TurboRoulette, drawn over the road without depth writes, with
// StadiumRoadTurboRouletteD and StadiumRoadTurboN; TMUF's plain turbo pads are alpha-tested decals
// (capture 237). The game draws them bright whatever lies on the road; the effects shaded them as
// the road below (its stencil class): the floodlight mast's shadow over a glowing pad, the pad
// greyed by the night. Told by "Turbo" in the shader's or the diffuse texture's file name (case ignored);
// the plugin tags their draws (Pipeline::kSelfLitBit; a decal without depth writes keeps the road's class).
bool selfLitOf(const void* shader) {
    if (g_legacy || !shader) return false;
    static StampedCache<bool> cache;
    const MaterialStamp stamp = materialStamp(shader);
    if (const bool* known = cache.find(shader, stamp)) return *known;
    wchar_t path[512] = {};
    bool pad = false;
    if (nodFilePath(shader, path, 512)) {
        // The shader's file name or the diffuse (first) texture's, not every texture's: the
        // FreeWheeling blocks use the pad's normal map (src/selflit.h).
        wchar_t textures[2048] = {};
        textureFiles(shader, textures, 2048);
        pad = selflit::isBoosterPad(path, textures);
        static int s_logged = 0;
        if (pad && s_logged < 16) {
            s_logged++;
            TMVS_LOG("engine: booster pad material %ls: keeps the game's own light (no shadows, night or relighting on it)", path);
        }
    }
    return cache.put(shader, stamp, pad);
}

// See-through scenery glass (selflit::isSceneryGlass), one look per material and map.
bool sceneryGlassOf(const void* shader) {
    if (g_legacy || !shader) return false;
    static StampedCache<bool> cache;
    const MaterialStamp stamp = materialStamp(shader);
    if (const bool* known = cache.find(shader, stamp)) return *known;
    wchar_t path[512] = {};
    bool glass = false;
    if (nodFilePath(shader, path, 512)) {
        wchar_t textures[2048] = {};
        textureFiles(shader, textures, 2048);
        glass = selflit::isSceneryGlass(path, textures);
        static int s_logged = 0;
        if (glass && s_logged < 16) {
            s_logged++;
            const wchar_t* end = wcsstr(textures, L"; ");
            TMVS_LOG("engine: scenery glass %.*ls (%ls): its copy into the readable depth writes its depth (the mod's sky stays behind it)",
                     static_cast<int>(end ? end - textures : wcslen(textures)), textures, path);
        }
    }
    return cache.put(shader, stamp, glass);
}

// The environment's painted horizon: TMUF Island's IslandSkyPC1 is a ring around the map with
// the sunset painted on (it writes depth, so the mod's sky can't replace it; the sea mirrors
// it). Not Sky\SkyDay (the generic dome, at the sky's depth anyway).
bool isPaintedHorizon(const void* shader) {
    static StampedCache<bool> cache;
    if (!shader) return false;
    const MaterialStamp stamp = materialStamp(shader);
    if (const bool* known = cache.find(shader, stamp)) return *known;
    wchar_t path[512] = {};
    bool horizon = false;
    if (nodFilePath(shader, path, 512)) {
        const wchar_t* file = wcsrchr(path, L'\\');
        file = file ? file + 1 : path;
        horizon = wcsstr(file, L"SkyPC") && !wcsstr(path, L"\\Sky\\") && !wcsstr(path, L"\\Menu");
        if (horizon) TMVS_LOG("engine: %ls is the painted horizon (left out under night skies)", path);
    }
    return cache.put(shader, stamp, horizon);
}

// The game's cloud sprites (selflit::isGameClouds), in every pass: the image, the water's mirror, and the clouds'
// own light mask (CloudsRenderOcc), which nothing but their shader reads.
bool isGameClouds(const void* shader) {
    static StampedCache<bool> cache;
    if (!shader) return false;
    const MaterialStamp stamp = materialStamp(shader);
    if (const bool* known = cache.find(shader, stamp)) return *known;
    wchar_t path[512] = {};
    const bool clouds = nodFilePath(shader, path, 512) && selflit::isGameClouds(path);
    static int s_logged = 0;
    if (clouds && s_logged < 8) {
        s_logged++;
        TMVS_LOG("engine: %ls draws the game's clouds (left out while the look has its own sky or clouds)", path);
    }
    return cache.put(shader, stamp, clouds);
}

// A part of the game's sky the look replaces: its draw is left out.
bool skipSkyDraw(const void* shader) {
    return (g_hideGameSky && isPaintedHorizon(shader)) || (g_hideGameClouds && isGameClouds(shader));
}

void censusShader(const void* shader) {
    static std::unordered_set<const void*> seen;
    if (!shader || seen.size() >= 4096 || !seen.insert(shader).second) return;
    wchar_t path[512] = {};
    if (nodFilePath(shader, path, 512)) TMVS_LOG("shader %p: %ls", shader, path);
    else TMVS_LOG("shader %p: (no file)", shader);
}

// The cars' own materials (Vehicles\..., the glass and rear lights included; not their smoke, chunks and
// wheel marks): what photo mode's Hide car leaves out, from the shader file like classify().
bool isVehicle(const void* shader) {
    static StampedCache<bool> cache;
    if (!shader) return false;
    const MaterialStamp stamp = materialStamp(shader);
    if (const bool* known = cache.find(shader, stamp)) return *known;
    wchar_t path[512] = {};
    bool vehicle = false;
    if (nodFilePath(shader, path, 512) && !wcsstr(path, L"\\Menu")) {
        const wchar_t* file = wcsrchr(path, L'\\');
        file = file ? file + 1 : path;
        vehicle = (wcsstr(path, L"Vehicles\\") || wcsstr(path, L"Vehicles/")) && _wcsnicmp(file, L"Particle", 8) && _wcsnicmp(file, L"WheelMarks", 10);
    }
    return cache.put(shader, stamp, vehicle);
}

// Hide car, every pass: the cars' colour draws use Vehicles shaders, but the same visuals are drawn again
// by passes with other shaders (the shadow maps, volumes and depth passes: a car-shaped black patch stayed
// where the car was). A draw is the car's when its shader is a vehicle's or its corpus's item (CHmsCorpus
// +0x48, the one blockorder reads) is one a vehicle shader drew: the items are learned from the colour
// draws, which are skipped like all the others, and forgotten with the map.
constexpr size_t kCorpusItemOffset = 0x48;
constexpr size_t kDelayedCorpusOffset = 0x00;
std::unordered_set<uintptr_t> g_vehicleItems;
LONG g_vehicleItemsMap = -1;

uintptr_t corpusItem(const void* corpus) {
    if (!corpus) return 0;
    __try {
        return *reinterpret_cast<const uintptr_t*>(static_cast<const BYTE*>(corpus) + kCorpusItemOffset);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

uintptr_t delayedItem(const void* delayed) {
    if (!delayed) return 0;
    __try {
        return corpusItem(*reinterpret_cast<void* const*>(static_cast<const BYTE*>(delayed) + kDelayedCorpusOffset));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// 0 = draw, 1 = skip here (a draw of a known car item under another shader), 2 = a car's own colour draw:
// it goes on to the device hook (carDrawNow), which skips it and learns the draw's vertex buffer, so the
// passes that draw the same mesh under other shaders (shadows, depth) are found there.
int skipCarDraw(const void* shader, uintptr_t item) {
    if (!g_hideCars) return 0;
    if (g_vehicleItemsMap != g_mapLoads) {
        g_vehicleItems.clear();
        g_vehicleItemsMap = g_mapLoads;
    }
    if (isVehicle(shader)) {
        if (item && g_vehicleItems.size() < 512 && g_vehicleItems.insert(item).second) {
            static int s_lines = 0;
            if (s_lines < 10) {
                s_lines++;
                TMVS_LOG("engine: hide car: %u item(s) of the cars known", static_cast<unsigned>(g_vehicleItems.size()));
            }
        }
        return 2;
    }
    return item && g_vehicleItems.count(item) != 0 ? 1 : 0;
}

void __fastcall drawShaderDetour(void* self, void* edx, void* shader, void* corpus, void* tree, void* visual) {
    const void* previous = g_currentShader;
    const uintptr_t previousItem = g_currentItem;
    g_currentShader = shader;
    g_currentItem = corpusItem(corpus);
    if (g_shaderCensus) censusShader(shader);
    // The block this draw belongs to gives the device wrapper its depth bias rank (blockorder.h).
    const int previousRank = blockorder::beginDraw(corpus, false);
    const int car = g_hideCars ? skipCarDraw(shader, g_currentItem) : 0;
    if (!skipSkyDraw(shader) && car != 1) {
        g_carDrawNow = car == 2;
        g_drawShader(self, edx, shader, corpus, tree, visual);
        g_carDrawNow = false;
    }
    blockorder::endDraw(previousRank);
    g_currentShader = previous;
    g_currentItem = previousItem;
}

void __fastcall drawPassDetour(void* self, void* edx, void* delayed) {
    const void* previous = g_currentShader;
    const uintptr_t previousItem = g_currentItem;
    g_currentShader = *reinterpret_cast<void* const*>(static_cast<const BYTE*>(delayed) + kDelayedRenderShader);
    g_currentItem = delayedItem(delayed);
    if (g_shaderCensus) censusShader(g_currentShader);
    const int previousRank = blockorder::beginDraw(delayed, true);
    const int car = g_hideCars ? skipCarDraw(g_currentShader, g_currentItem) : 0;
    if (!skipSkyDraw(g_currentShader) && car != 1) {
        g_carDrawNow = car == 2;
        g_drawPass(self, edx, delayed);
        g_carDrawNow = false;
    }
    blockorder::endDraw(previousRank);
    g_currentShader = previous;
    g_currentItem = previousItem;
}

bool isSunLight(const void* corpusLight) {
    __try {
        const BYTE* item = *reinterpret_cast<const BYTE* const*>(static_cast<const BYTE*>(corpusLight) + 0x48);
        if (!item) return false;
        void* light = *reinterpret_cast<void* const*>(item + 0x88);
        if (!light) return false;
        using TypeFn = int(__fastcall*)(void*, void*);
        const TypeFn type = *reinterpret_cast<const TypeFn*>(*reinterpret_cast<const BYTE* const*>(light) + 0x78);
        return type(light, nullptr) == 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The sun's flare is reported as hidden: the engine fades it out as when the sun goes behind
// something (no abrupt cut, and it comes back the same way).
void __fastcall lensFlareDetour(void* self, void* edx, void* light, const void* position, float size, int testVisible, float extra) {
    // Counted for the log (the sun came back in end-of-race replays: is it its flare?).
    const bool sun = isSunLight(light);
    g_flares[sun ? 1 : 0]++;
    if (sun) sunDiagFlare(light);
    if (g_hideSunFlare && testVisible && sun) {
        testVisible = 0;
        g_flares[2]++;
    }
    g_lensFlare(self, edx, light, position, size, testVisible, extra);
}

// The game's key presses come as DirectInput's buffered data too, not only its state: CInputPortDx8::
// GatherLatestInputs (TMNF 0x008fbcc0) reads every device with GetDeviceData (IDirectInputDevice8 slot 10,
// 32 DIDEVICEOBJECTDATA a call) and makes the game's input events of them (respawn, give up, enter). The
// emptied state array above didn't stop those: Backspace in the menu's search box still respawned the
// car while the log said "held back" (my run 2026-11-29 19:58:41, three respawns inside the hold).
// While a text field has the keys, the keyboard's key-down events are dropped there; key-up events stay,
// so a key held when the field took the keys is let go in the game as well.
using GetDeviceDataFn = HRESULT(__stdcall*)(void* self, DWORD objectSize, void* data, DWORD* inOut, DWORD flags);
GetDeviceDataFn g_getDeviceData = nullptr;
void* volatile g_keyboardDevice = nullptr; // the keyboard's IDirectInputDevice8 (the 256-byte state read's)
volatile LONG g_droppedKeyDowns = 0;


HRESULT __stdcall getDeviceDataDetour(void* self, DWORD objectSize, void* data, DWORD* inOut, DWORD flags) {
    const HRESULT hr = g_getDeviceData(self, objectSize, data, inOut, flags);
    if (SUCCEEDED(hr) && self == g_keyboardDevice && keyboardBlocked() && inOut && data && !(flags & 1 /* DIGDD_PEEK */)) {
        const DWORD before = *inOut;
        *inOut = keys::keyEventsFilter(data, objectSize, before);
        if (*inOut != before) InterlockedExchangeAdd(&g_droppedKeyDowns, static_cast<LONG>(before - *inOut));
    }
    return hr;
}

// Once, from the keyboard's first state read: its DirectInput device's GetDeviceData through ours. The
// slot is shared by every device of dinput8's class (mouse, pads): the detour only touches the keyboard's.
void hookKeyboardData(void* inputDevice) {
    static bool s_tried = false;
    if (s_tried || !inputDevice) return;
    s_tried = true;
    __try {
        void* di = *reinterpret_cast<void**>(static_cast<BYTE*>(inputDevice) + 0x3c);
        if (!di) return;
        g_keyboardDevice = di;
        void** vtable = *reinterpret_cast<void***>(di);
        void** slot = &vtable[10];
        if (*slot == reinterpret_cast<void*>(&getDeviceDataDetour)) return;
        DWORD old = 0;
        if (!VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) return;
        g_getDeviceData = reinterpret_cast<GetDeviceDataFn>(*slot);
        *slot = reinterpret_cast<void*>(&getDeviceDataDetour);
        VirtualProtect(slot, sizeof(void*), old, &old);
        TMVS_LOG("keys: the keyboard's buffered key events hooked too (menu text fields hold back Backspace, Enter, Delete)");
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_keyboardDevice = nullptr;
    }
}

int __cdecl readInputDetour(void* device, void* state, unsigned long size) {
    if (size == 256 && !g_getDeviceData) hookKeyboardData(device);
    const int ok = g_readInput(device, state, size);
    if (ok && state && size == 256 && keyboardBlocked()) memset(state, 0, 256);
    if (g_swallowEscape) {
        if (GetAsyncKeyState(VK_ESCAPE) < 0) {
            if (ok && state && size == 256) static_cast<BYTE*>(state)[0x01] = 0; // DIK_ESCAPE
        } else {
            g_swallowEscape = false; // released: the game may have it again
        }
    }
    return ok;
}

void __fastcall interfaceSetDetour(void* self, void* edx, int visible) {
    g_interface = self;
    g_interfaceWanted = visible;
    g_interfaceLoads = g_mapLoads;
    g_interfaceSet(self, edx, g_hideOverlay ? 0 : visible);
}

// Applies the photo mode's wish at once (the game only calls the setter when its own flags
// change). Only for the interface of the current map: an older one is freed.
void applyInterfaceVisibility() {
    if (!g_interfaceSet || !g_interface || g_interfaceLoads != g_mapLoads) return;
    __try {
        g_interfaceSet(g_interface, nullptr, g_hideOverlay ? 0 : g_interfaceWanted);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_interface = nullptr;
    }
}

void __fastcall mediaInterfaceDetour(void* self, void* edx, int visible) {
    g_mediaTracker = self;
    g_mediaWanted = visible;
    if (g_hideEditor) g_mediaApplied = self;
    g_mediaInterface(self, edx, g_hideEditor ? 0 : visible);
}

// The open replay editor: the app's editor when it is a MediaTracker (its vtable), null otherwise. Not
// depending on the game having called the interface setter before.
void* currentMediaTracker() {
    if (!g_build || !g_app) return nullptr;
    __try {
        const BYTE* app = static_cast<const BYTE*>(g_app);
        if (!readable(app + kAppEditorPointer, sizeof(void*))) return nullptr;
        void* editor = *reinterpret_cast<void* const*>(app + kAppEditorPointer);
        if (!editor || !readable(editor, 0xe0 + sizeof(int))) return nullptr;
        return *reinterpret_cast<const uintptr_t*>(editor) == rebase(g_build->mediaTrackerVTable) ? editor : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// Calls the game's own SetVisibleInterface on the open MediaTracker now (photo mode hides it, or gives
// it back what the game wanted): the game only calls it when its own state changes, which may be never
// while photo mode is on.
void applyEditorVisibility() {
    if (!g_mediaInterface) return;
    void* tracker = currentMediaTracker();
    if (!tracker) tracker = g_mediaTracker;
    if (!tracker) return;
    __try {
        if (tracker != g_mediaTracker) {
            g_mediaTracker = tracker;
            g_mediaWanted = *reinterpret_cast<const int*>(static_cast<const BYTE*>(tracker) + 0xdc); // its wish (+0xdc)
        }
        const int visible = g_hideEditor ? 0 : g_mediaWanted;
        g_mediaInterface(tracker, nullptr, visible);
        g_mediaApplied = g_hideEditor ? tracker : nullptr;
        TMVS_LOG("engine: the replay editor's interface %s (photo mode): SetVisibleInterface(%d) on %p", g_hideEditor ? "hidden" : "given back", visible, tracker);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_mediaTracker = nullptr;
        g_mediaApplied = nullptr;
    }
}

void __fastcall respawnDetour(void* self, void* edx, void* player, int flag) {
    InterlockedIncrement(&g_respawns);
    g_respawn(self, edx, player, flag);
}

int __fastcall removeBlockDetour(void* self, void* edx, void* block) {
    InterlockedIncrement(&g_blocksRemoved);
    blockorder::invalidate();
    return g_removeBlock(self, edx, block);
}

// The file a loaded map came from, through the engine's file system: the map's file node
// and its path on disk (GetFullName(path, 0, 0), as the game itself does before writing a
// file). Guarded: a wrong address must not take the game down with it.
using GetFidFileFn = void*(__cdecl*)(const void*);
using FidFullNameFn = void(__fastcall*)(const void*, void*, void*, int, int);
struct FastStringInt {
    uint32_t size;
    wchar_t* text; // empty: the engine's shared empty string, never null
};

bool nodFilePath(const void* nod, wchar_t* out, size_t size) {
    __try {
        const void* fid = reinterpret_cast<GetFidFileFn>(rebase(g_build->getFidFile))(nod);
        if (!fid) return false;
        // The path is appended to this string; its buffer stays with the game's allocator
        // (a few bytes per map load).
        FastStringInt name = {0, *reinterpret_cast<wchar_t**>(rebase(g_build->emptyString))};
        reinterpret_cast<FidFullNameFn>(rebase(g_build->fidFullName))(fid, nullptr, &name, 0, 0);
        if (!name.text || name.size == 0 || name.size >= size) return false;
        wcsncpy_s(out, size, name.text, _TRUNCATE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::string toUtf8(const wchar_t* text, int length) {
    if (length <= 0) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text, length, nullptr, 0, nullptr, nullptr);
    std::string out(n > 0 ? n : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, text, length, &out[0], n, nullptr, nullptr);
    return out;
}

// The comments the map holds in memory (from its file, or as the editor changed them).
bool commentsInMemory(const void* challenge, wchar_t* out, size_t size) {
    __try {
        const FastStringInt* s = reinterpret_cast<const FastStringInt*>(static_cast<const BYTE*>(challenge) + kChallengeComments);
        if (!s->text || s->size >= size) return false;
        memcpy(out, s->text, s->size * sizeof(wchar_t));
        out[s->size] = L'\0';
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void readMapComments(const void* challenge) {
    static wchar_t text[16384];
    std::string comments;
    const char* source = "none";
    if (commentsInMemory(challenge, text, 16384) && text[0]) {
        comments = toUtf8(text, static_cast<int>(wcslen(text)));
        source = "map";
    } else {
        // Not loaded with the map: the file's header has them.
        wchar_t path[1024] = {};
        if (nodFilePath(challenge, path, 1024) && gbx::readMapComments(path, comments) && !comments.empty()) source = "file";
    }
    TMVS_LOG("engine: map loaded, comments: %s", source);
    g_mapComments = comments;
    InterlockedIncrement(&g_mapLoads);
}

// Once a map: how often keepNight put the weather back (a replay or a clip that keeps setting
// the clock would otherwise jump it unseen once the drift log's 20 lines are used up).
void reportNightJumps() {
    if (g_nightJumps > 0) TMVS_LOG("engine: real night kept: the weather was put back to midnight %d times on the last map", g_nightJumps);
    g_nightJumps = 0;
}

void __fastcall setChallengeDetour(void* self, void* edx, void* challenge) {
    g_app = self;
    // Another map (or none: back to the menu): the objects of the last one go with it. Not the
    // weather, time of day and forced midnight of the map just loaded (its load came first).
    g_freeCam = nullptr;
    g_mediaTracker = nullptr; // freed with its editor
    g_mediaApplied = nullptr;
    g_racePlayer = nullptr;
    g_race = nullptr;
    g_clipPlayer = nullptr;
    if (!challenge || challenge != g_sceneChallenge) {
        reportNightJumps();
        g_weather = nullptr;
        g_nightForced = false;
        g_bakedAtNight = false;
        g_mapDayTime = -1.0f;
        g_sceneChallenge = nullptr;
    }
    g_setChallenge(self, edx, challenge);
    blockorder::setChallenge(challenge);
    if (!challenge) InterlockedIncrement(&g_mapCloses);
}

void* currentChallenge() {
    if (!g_app) return nullptr;
    void* const* slot = reinterpret_cast<void* const*>(static_cast<const BYTE*>(g_app) + kAppChallenge);
    return readable(slot, sizeof(void*)) ? *slot : nullptr;
}

using SetStringFn = void(__fastcall*)(void*, void*, const void*);
struct StringParamInt {
    const wchar_t* text;
    uint32_t size;
    int checked;
};

bool writeComments(void* challenge, const wchar_t* text, uint32_t length) {
    __try {
        const StringParamInt param = {text, length, 0};
        reinterpret_cast<SetStringFn>(rebase(g_build->setString))(static_cast<BYTE*>(challenge) + kChallengeComments, nullptr, &param);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The two map-load calls of GetModPackDesc the mod answers (the decoration's and the load
// screen's); the others (the map's header when it is saved, the network's downloads) get the
// game's own answer. Also left when the game's code throws through it.
struct ModPackScope {
    bool loadScreen;
    explicit ModPackScope(bool screen) : loadScreen(g_modScopeLoadScreen) {
        if (g_modScopeDepth++ == 0) g_modScopeThread = GetCurrentThreadId();
        g_modScopeLoadScreen = screen;
    }
    ~ModPackScope() {
        g_modScopeDepth--;
        g_modScopeLoadScreen = loadScreen;
    }
};

// A pack's name as the game keeps it ("Skins\Stadium\Mod\X.zip"). Guarded: a pack the game
// freed must not take it down.
bool packName(const void* pack, wchar_t* out, size_t size) {
    out[0] = L'\0';
    __try {
        const FastStringInt* s = reinterpret_cast<const FastStringInt*>(static_cast<const BYTE*>(pack) + kPackDescName);
        if (!s->text || s->size >= size) return false;
        memcpy(out, s->text, s->size * sizeof(wchar_t));
        out[s->size] = L'\0';
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out[0] = L'\0';
        return false;
    }
}

// The map's environment and decoration (names) and its own mod, read from the map as the game
// loads it. False when the map doesn't look as expected (then the game's answer stays).
bool readModPackAsk(const void* challenge, char* environment, char* decoration, size_t size, const void** own) {
    environment[0] = decoration[0] = '\0';
    *own = nullptr;
    __try {
        const BYTE* c = static_cast<const BYTE*>(challenge);
        const IdGetStringFn name = reinterpret_cast<IdGetStringFn>(rebase(g_build->idGetString));
        if (*reinterpret_cast<const uint32_t*>(c + kChallengeCollection) == 0xffffffffu) return false;
        const char* e = name(c + kChallengeCollection, nullptr);
        if (!e || !e[0]) return false;
        strncpy_s(environment, size, e, _TRUNCATE);
        if (*reinterpret_cast<const uint32_t*>(c + kChallengeDecoration) != 0xffffffffu) {
            const char* d = name(c + kChallengeDecoration, nullptr);
            if (d) strncpy_s(decoration, size, d, _TRUNCATE);
        }
        *own = *reinterpret_cast<const void* const*>(c + kChallengeMod);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The game's pack whose name ends in `tail` ("\Stadium\Mod\X.zip") and that is on disk: the
// packs it found at start under Skins (CGameCtnApp::ScanDiskForSkins, the same objects a map
// linking that file gets). Only read; null when it has none (a zip added while it runs).
const void* findPack(const wchar_t* tail, size_t tailLength) {
    __try {
        const BYTE* manager = *reinterpret_cast<const BYTE* const*>(rebase(g_build->packManager));
        if (!manager) return nullptr;
        const uint32_t count = *reinterpret_cast<const uint32_t*>(manager + kPackManagerPacks);
        const BYTE* const* packs = *reinterpret_cast<const BYTE* const* const*>(manager + kPackManagerPacks + 4);
        if (!packs || count > 100000) return nullptr;
        for (uint32_t i = 0; i < count; i++) {
            const BYTE* pack = packs[i];
            if (!pack || !*reinterpret_cast<const void* const*>(pack + kPackDescFile)) continue;
            const FastStringInt* name = reinterpret_cast<const FastStringInt*>(pack + kPackDescName);
            if (!name->text || name->size < tailLength) continue;
            if (_wcsnicmp(name->text + (name->size - tailLength), tail, tailLength) == 0) return pack;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return nullptr;
}

std::wstring modTail(const char* environment, const std::wstring& file) {
    std::wstring tail = L"\\";
    for (const char* c = environment; *c; c++) tail += static_cast<wchar_t>(static_cast<unsigned char>(*c));
    return tail + L"\\Mod\\" + file;
}

// "Skins\Stadium\Mod\X.zip" -> "X.zip" (UTF-8), for the log.
std::string shortPackName(const wchar_t* name) {
    const wchar_t* slash = wcsrchr(name, L'\\');
    const wchar_t* start = slash ? slash + 1 : name;
    return toUtf8(start, static_cast<int>(wcslen(start)));
}

// The pack the chooser wants for this map: `gamePack` is the game's own answer (the map's mod,
// or the server's forced one). line: for the log ("Stadium: DarkBlue.zip (instead of ...)"),
// wanted: the pack's short name ("none"). False when the map doesn't look as expected.
bool decideModPack(void* challenge, void* gamePack, bool loadScreen, void** result, std::string& line, std::string& environmentName,
                   std::string& wanted) {
    char environment[64], decoration[64];
    const void* own = nullptr;
    *result = gamePack;
    if (!readModPackAsk(challenge, environment, decoration, sizeof(environment), &own)) return false;
    environmentName = environment;
    wchar_t ownName[512] = {}, gameName[512] = {};
    if (own) packName(own, ownName, 512);
    if (gamePack) packName(gamePack, gameName, 512);
    ModPackAsk ask;
    ask.environment = environment;
    ask.decoration = decoration;
    ask.mapMod = own ? ownName : nullptr;
    ask.loadScreen = loadScreen;
    const ModPackAnswer answer = g_chooseModPack(ask);
    const std::string instead = own ? " (instead of the map's " + shortPackName(ownName) + ")" : " (the map has none)";
    const std::string game = gamePack ? shortPackName(gameName) : std::string("none");
    line = std::string(environment) + ": ";
    wanted = game;
    if (answer.kind == ModPackAnswer::None) {
        *result = nullptr;
        wanted = "none";
        line += "none" + (own ? instead : std::string());
    } else if (answer.kind == ModPackAnswer::Pack) {
        const std::wstring tail = modTail(environment, answer.file);
        const std::string file = toUtf8(answer.file.c_str(), static_cast<int>(answer.file.size()));
        if (void* pack = const_cast<void*>(findPack(tail.c_str(), tail.size()))) {
            *result = pack;
            wanted = file;
            line += file + instead;
        } else {
            line += file + " is not loaded yet (restart TrackMania), map's own: " + game;
        }
    } else {
        line += "map's own: " + game;
    }
    if (!answer.note.empty()) line += "; " + answer.note;
    return true;
}

void* chooseModPack(void* challenge, void* gamePack) {
    void* result = gamePack;
    std::string line, environment, wanted;
    if (!decideModPack(challenge, gamePack, g_modScopeLoadScreen, &result, line, environment, wanted)) return gamePack;
    // Once a map: the load screen asks the same just before.
    if (!g_modScopeLoadScreen) {
        TMVS_LOG("modpack: %s", line.c_str());
        g_modPackStatus = line;
    }
    return result;
}

void* __fastcall modPackDescDetour(void* challenge, void* edx, const void* forcedMods) {
    void* const pack = g_modPackDesc(challenge, edx, forcedMods);
    if (!g_chooseModPack || g_modScopeDepth <= 0 || g_modScopeThread != GetCurrentThreadId()) return pack;
    return chooseModPack(challenge, pack);
}

// --- Resource packs switched while a map is loaded ------------------------------------------
// The engine's own path for a mod file that arrives while a map runs (a map's mod downloaded
// during a race): CSystemPackManager::UpdatePacksAvailabilityAndUse calls the waiting nod's
// OnPackAvailable(old fid, new fid); CPlugBitmap::OnPackAvailable loads the image of the new fid
// (CSystemArchiveNod::LoadFromFid) and gives it to the bitmap (SetImage: SetDirty, the renderer
// makes its texture again). The live switch does the same for every texture of the environment:
// the decoration's skin (the decoration article's CGameSkin, +0x58) lists the game's folders a
// mod replaces (+0x34, CSystemFids), the folder's name in the zip (+0x40, CFastString) and the
// file class (+0x4c); a file there is looked up in a pack as <name>\<path without extension>
// (CSystemFidParameters::DoOneRemap, CSystemPackManager::SimpleGetPackElem), as at map load.
// Nothing of the map, the network or the race is touched: only bitmaps' images, and the loaded
// articles' cache key (s_LoadedArticles_DecoSkin), so that the next map knows what they show.
constexpr size_t kArticleSkin = 0x58;          // CGameSkin*
constexpr size_t kSkinFolders = 0x34;          // CFastBuffer<CMwNod*>: the game's folders (CSystemFids) a pack replaces
constexpr size_t kSkinNames = 0x40;            // CFastBuffer<CFastString>: their names in a pack ("Image")
constexpr size_t kSkinClassIds = 0x4c;         // CFastBuffer<ulong>: the class of their files
constexpr size_t kFidsFiles = 0x1c;            // CSystemFids: CFastBuffer<CSystemFid*>
constexpr size_t kFidsFolders = 0x28;          // CSystemFids: CFastBuffer<CSystemFids*>
constexpr size_t kFidsName = 0x40;             // CSystemFids: CFastStringInt
constexpr size_t kFidNod = 0x20;               // CSystemFid: the nod loaded from it
constexpr size_t kFidVariants = 0x24;          // CSystemFid: CFastBuffer<CSystemFid*>, loaded with other fid parameters
constexpr size_t kFidBase = 0x30;              // CSystemFid: a variant's base fid (0: none)
constexpr size_t kFidFileName = 0x74;          // CSystemFidFile: CFastStringInt
constexpr size_t kNodFid = 0x08;               // CMwNod: its fid
constexpr size_t kImageBitmap = 0x14;          // CPlugFileImg: the bitmap it was last given to
constexpr size_t kBitmapImage = 0x48;          // CPlugBitmap: its CPlugFileImg
constexpr unsigned kClassFids = 0x0b009000, kClassFidFile = 0x0b00a000, kClassFileImg = 0x09025000;
constexpr int kOnPackAvailableSlot = 0x50 / 4;
using IsKindFn = int(__fastcall*)(const void*, void*, unsigned);
using ArticleFromIdentFn = void*(__fastcall*)(void*, void*, const void*);
using PackElemFn = void*(__fastcall*)(void*, void*, void*, const void*, unsigned, int*, int);
using PackAvailableFn = void(__fastcall*)(void*, void*, void*, void*);
struct FastString {
    uint32_t size;
    const char* text;
};

bool isKind(const void* nod, unsigned classId) {
    if (!nod) return false;
    void* const* table = *reinterpret_cast<void* const* const*>(nod);
    return reinterpret_cast<IsKindFn>(table[4])(nod, nullptr, classId) != 0;
}

struct LiveSwap {
    void* manager = nullptr;
    void* from = nullptr;     // the pack the textures show now (null: the game's own)
    void* to = nullptr;       // the one they get
    unsigned classId = 0;
    int files = 0, swapped = 0, unchanged = 0, failed = 0;
};

void* packFile(LiveSwap& s, void* pack, const char* path) {
    if (!pack) return nullptr;
    const FastString name = {static_cast<uint32_t>(strlen(path)), path};
    int pending = 0;
    return reinterpret_cast<PackElemFn>(rebase(g_build->packElem))(s.manager, nullptr, pack, &name, s.classId, &pending, 0);
}

// The bitmap showing `image` (null: none, or not a plain CPlugBitmap).
void* bitmapOf(const void* image) {
    if (!image || !isKind(image, kClassFileImg)) return nullptr;
    void* bitmap = *reinterpret_cast<void* const*>(static_cast<const BYTE*>(image) + kImageBitmap);
    if (!bitmap || *reinterpret_cast<void* const*>(static_cast<const BYTE*>(bitmap) + kBitmapImage) != image) return nullptr;
    void* const* table = *reinterpret_cast<void* const* const*>(bitmap);
    if (reinterpret_cast<uintptr_t>(table[kOnPackAvailableSlot]) != rebase(g_build->bitmapPackAvailable)) return nullptr;
    return bitmap;
}

// One file of a skin folder: every bitmap showing it (from the game's file, a variant of it, or
// the pack shown now) gets the file of the new pack, or the game's own.
// The nods loaded from a fid and from its variants (the same file loaded with other fid
// parameters, as a skinned load does), up to the array's end.
void addLoaded(void* fid, void** images, int& count, int size) {
    if (!fid) return;
    if (count < size) images[count++] = *reinterpret_cast<void**>(static_cast<BYTE*>(fid) + kFidNod);
    const uint32_t variants = *reinterpret_cast<const uint32_t*>(static_cast<BYTE*>(fid) + kFidVariants);
    void* const* variant = *reinterpret_cast<void* const* const*>(static_cast<BYTE*>(fid) + kFidVariants + 4);
    for (uint32_t i = 0; variant && i < variants && count < size; i++) {
        if (variant[i]) images[count++] = *reinterpret_cast<void**>(static_cast<BYTE*>(variant[i]) + kFidNod);
    }
}

void swapFile(LiveSwap& s, void* fid, const char* path) {
    void* target = packFile(s, s.to, path);
    if (!target) target = fid;
    constexpr int kMax = 24;
    void* images[kMax] = {};
    int count = 0;
    addLoaded(fid, images, count, kMax);
    addLoaded(packFile(s, s.from, path), images, count, kMax);
    if (target != fid) addLoaded(target, images, count, kMax);
    void* done[kMax] = {};
    int doneCount = 0;
    for (int i = 0; i < count; i++) {
        void* bitmap = bitmapOf(images[i]);
        if (!bitmap) continue;
        bool seen = false;
        for (int k = 0; k < doneCount; k++) seen |= done[k] == bitmap;
        if (seen) continue;
        done[doneCount++] = bitmap;
        void* shown = *reinterpret_cast<void**>(static_cast<BYTE*>(images[i]) + kNodFid);
        // A variant of the file is the file (other fid parameters, the same pixels).
        if (shown == target || (shown && *reinterpret_cast<void**>(static_cast<BYTE*>(shown) + kFidBase) == target)) {
            s.unchanged++;
            continue;
        }
        __try {
            void* const* table = *reinterpret_cast<void* const* const*>(bitmap);
            reinterpret_cast<PackAvailableFn>(table[kOnPackAvailableSlot])(bitmap, nullptr, shown, target);
            void* now = *reinterpret_cast<void**>(static_cast<BYTE*>(bitmap) + kBitmapImage);
            void* nowFid = now ? *reinterpret_cast<void**>(static_cast<BYTE*>(now) + kNodFid) : nullptr;
            if (nowFid && (nowFid == target || *reinterpret_cast<void**>(static_cast<BYTE*>(nowFid) + kFidBase) == target)) s.swapped++;
            else s.failed++;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            s.failed++;
        }
    }
}

// A CFastStringInt as ASCII (file and folder names of the game's data are), false if too long.
bool asciiName(const BYTE* fastString, char* out, size_t size) {
    const FastStringInt* name = reinterpret_cast<const FastStringInt*>(fastString);
    if (!name->text || name->size == 0 || name->size >= size) return false;
    for (uint32_t i = 0; i < name->size; i++) out[i] = name->text[i] < 128 ? static_cast<char>(name->text[i]) : '_';
    out[name->size] = '\0';
    return true;
}

// The files of a game folder and its sub-folders, `prefix` their path in a pack so far
// ("Image\" , "Image\Sub\").
void swapFolder(LiveSwap& s, const BYTE* folder, const char* prefix, int depth) {
    if (depth > 4) return;
    const uint32_t files = *reinterpret_cast<const uint32_t*>(folder + kFidsFiles);
    void* const* file = *reinterpret_cast<void* const* const*>(folder + kFidsFiles + 4);
    for (uint32_t i = 0; file && i < files && i < 100000; i++) {
        void* fid = file[i];
        if (!fid || !isKind(fid, kClassFidFile) || *reinterpret_cast<void* const*>(static_cast<BYTE*>(fid) + kFidBase)) continue;
        char name[260], path[600];
        if (!asciiName(static_cast<BYTE*>(fid) + kFidFileName, name, sizeof(name))) continue;
        if (char* dot = strrchr(name, '.')) *dot = '\0'; // the pack is searched by base name and class
        snprintf(path, sizeof(path), "%s%s", prefix, name);
        s.files++;
        swapFile(s, fid, path);
    }
    const uint32_t folders = *reinterpret_cast<const uint32_t*>(folder + kFidsFolders);
    const BYTE* const* sub = *reinterpret_cast<const BYTE* const* const*>(folder + kFidsFolders + 4);
    for (uint32_t i = 0; sub && i < folders && i < 10000; i++) {
        char name[260], path[600];
        if (!sub[i] || !asciiName(sub[i] + kFidsName, name, sizeof(name))) continue;
        snprintf(path, sizeof(path), "%s%s%s", prefix, name, name[strlen(name) - 1] == '\\' ? "" : "\\");
        swapFolder(s, sub[i], path, depth + 1);
    }
}

// Every folder of the decoration's skin. False: no skin, or the game's memory is not as expected.
bool swapSkin(void* challenge, LiveSwap& s, char* why, size_t whySize) {
    __try {
        void* catalog = *reinterpret_cast<void* const*>(rebase(g_build->globalCatalog));
        s.manager = *reinterpret_cast<void* const*>(rebase(g_build->packManager));
        if (!catalog || !s.manager) {
            strncpy_s(why, whySize, "no catalog or pack manager", _TRUNCATE);
            return false;
        }
        void* article = reinterpret_cast<ArticleFromIdentFn>(rebase(g_build->articleFromIdent))(catalog, nullptr, static_cast<BYTE*>(challenge) + kChallengeDecoration);
        const BYTE* skin = article ? *reinterpret_cast<const BYTE* const*>(static_cast<BYTE*>(article) + kArticleSkin) : nullptr;
        if (!skin) {
            strncpy_s(why, whySize, article ? "the decoration has no skin" : "the decoration was not found", _TRUNCATE);
            return false;
        }
        const uint32_t count = *reinterpret_cast<const uint32_t*>(skin + kSkinFolders);
        const BYTE* const* folders = *reinterpret_cast<const BYTE* const* const*>(skin + kSkinFolders + 4);
        const FastString* names = *reinterpret_cast<const FastString* const*>(skin + kSkinNames + 4);
        const unsigned* classes = *reinterpret_cast<const unsigned* const*>(skin + kSkinClassIds + 4);
        if (count > 64 || *reinterpret_cast<const uint32_t*>(skin + kSkinNames) != count || *reinterpret_cast<const uint32_t*>(skin + kSkinClassIds) != count) {
            strncpy_s(why, whySize, "the skin's folder lists don't match", _TRUNCATE);
            return false;
        }
        for (uint32_t i = 0; i < count; i++) {
            if (!folders[i] || !isKind(folders[i], kClassFids) || !names[i].text) continue;
            char prefix[300];
            const size_t n = names[i].size < 250 ? names[i].size : 250;
            memcpy(prefix, names[i].text, n);
            prefix[n] = '\0';
            if (n && prefix[n - 1] != '\\') strcat_s(prefix, "\\");
            s.classId = classes[i];
            swapFolder(s, folders[i], prefix, 0);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        strncpy_s(why, whySize, "the game's memory is not as expected", _TRUNCATE);
        return false;
    }
}

// The pack the loaded articles were skinned with, if they are this map's decoration's (same
// environment); false otherwise.
bool shownPack(void* challenge, void** pack) {
    __try {
        const uint32_t* ident = reinterpret_cast<const uint32_t*>(rebase(g_build->decoIdent));
        if (ident[1] != *reinterpret_cast<const uint32_t*>(static_cast<BYTE*>(challenge) + kChallengeDecoration + 4)) return false;
        *pack = *reinterpret_cast<void* const*>(rebase(g_build->decoSkin));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void setShownPack(void* pack) {
    __try {
        *reinterpret_cast<void**>(rebase(g_build->decoSkin)) = pack;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void* gameModPack(void* challenge) {
    __try {
        const void* forced = g_app ? static_cast<const BYTE*>(g_app) + kAppForcedMods : nullptr;
        return g_modPackDesc(challenge, nullptr, forced);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

bool liveSwitchReady() {
    return g_modPackDesc && g_chooseModPack && g_build->articleFromIdent && !g_loadingChallenge && g_modScopeDepth == 0;
}

void __fastcall loadProgressDetour(void* self, void* edx, void* challenge) {
    ModPackScope scope(true);
    g_loadProgress(self, edx, challenge);
}

// SGameCtnIdentifier of the decoration at +0xc4: id, collection (the environment), author.
void __fastcall loadDecorationDetour(void* self, void* edx, const void* forcedMods) {
    g_loadingChallenge = self;
    {
        ModPackScope scope(false);
        g_loadDecoration(self, edx, forcedMods);
    }
    g_loadingChallenge = nullptr;
    readMapComments(self);
    const void* collection = static_cast<const BYTE*>(self) + 0xc8;
    if (!readable(collection, sizeof(uint32_t))) return;
    const char* name = reinterpret_cast<IdGetStringFn>(rebase(g_build->idGetString))(collection, nullptr);
    if (!name || !readable(name, 1)) return;
    if (strncmp(name, g_environment, sizeof(g_environment)) != 0) TMVS_LOG("engine: environment %s", name);
    strncpy_s(g_environment, name, _TRUNCATE);
}

// The weather's clock as a fraction of the day: its two times (async, timed). False when the
// weather isn't the one that jumped last (gone, or another object at its address).
bool weatherClock(float& async, float& timed, int& mode, float& speed) {
    __try {
        const BYTE* weather = static_cast<const BYTE*>(g_weather);
        if (!weather || !readable(weather, kWeatherTimer + 4) || *reinterpret_cast<const void* const*>(weather) != g_weatherVtable) return false;
        const BYTE* timer = *reinterpret_cast<const BYTE* const*>(weather + kWeatherTimer);
        if (!timer || !readable(timer, 0x2c)) return false;
        const int period = *reinterpret_cast<const int*>(timer + 0x20);
        if (period <= 0) return false;
        async = static_cast<float>(*reinterpret_cast<const unsigned*>(timer + 0x18) % static_cast<unsigned>(period)) / static_cast<float>(period);
        timed = static_cast<float>(*reinterpret_cast<const unsigned*>(timer + 0x1c) % static_cast<unsigned>(period)) / static_cast<float>(period);
        mode = *reinterpret_cast<const int*>(timer + 0x14);
        speed = *reinterpret_cast<const float*>(timer + 0x28);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void noteNightClock() {
    __try {
        g_weatherVtable = g_weather && readable(g_weather, 4) ? *reinterpret_cast<const void* const*>(g_weather) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_weatherVtable = nullptr;
    }
    float async = 0.0f, timed = 0.0f, speed = 0.0f;
    int mode = 0;
    const bool known = weatherClock(async, timed, mode, speed);
    g_nightClock = known ? timed : -1.0f;
    g_nightClockAsync = known ? async : -1.0f;
}

void __fastcall jumpTimeDetour(void* self, void* edx, float time) {
    g_weather = self;
    g_weatherTime = time;
    const float wanted = g_nightForced ? 0.0f : time;
    if (g_jumpsLogged < 40) {
        g_jumpsLogged++;
        TMVS_LOG("engine: weather %p jumps to time of day %.3f%s", self, time, g_nightForced ? " -> 0 (real night)" : "");
    }
    g_jumpTime(self, edx, wanted);
    if (g_nightForced) noteNightClock();
}

void __fastcall raceTriggersDetour(void* self, void* edx, void* player, void* group) {
    // Called every frame of a race with the local (or watched) player: the neon trail's car.
    g_racePlayer = player;
    g_race = self;
    g_racePlayerTick = GetTickCount();
    g_raceTriggers(self, edx, player, group);
}

void __fastcall clipTriggersDetour(void* self, void* edx) {
    g_clipTriggers(self, edx);
}

// The moon's direction, as the game passes it to SetDOV: replaced in place, so the specular cube
// (built from the same vector afterwards) follows.
void* __fastcall moonDirectionDetour(void* matrix, void* edx, float* direction, int flag) {
    if (g_moonMode != 0 && direction) {
        __try {
            memcpy(g_moonGameTravel, direction, sizeof(g_moonGameTravel));
            if (g_moonMode == 1) memcpy(direction, g_moonTravel, sizeof(g_moonTravel));
            g_moonApplied = true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    return g_setDov(matrix, edx, direction, flag);
}

// The moon's colour: none with the moon off (the light's intensity and flags stay).
void* __fastcall moonColorDetour(void* light, void* edx, const float* rgb) {
    static const float kNone[3] = {};
    if (g_moonMode != 0 && rgb && !g_moonLogged) {
        g_moonLogged = true;
        __try {
            TMVS_LOG("engine: the game's moon (colour %.2f %.2f %.2f, towards %.2f %.2f %.2f) %s", rgb[0], rgb[1], rgb[2], -g_moonGameTravel[0],
                     -g_moonGameTravel[1], -g_moonGameTravel[2], g_moonMode == 1 ? "shines from the black hole" : "is off");
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    if (g_moonMode == 2) {
        g_moonApplied = true;
        return g_setBaseRgb(light, edx, kNone);
    }
    return g_setBaseRgb(light, edx, rgb);
}

int __fastcall cacheUpToDateDetour(void* self, void* edx) {
    blocklight::setLightMap(self);
    if (g_moonMode == 0) {
        // Up to date: the game takes the cached bake (its own day bake, see cacheSaveDetour) instead
        // of baking with the light of this load.
        const int upToDate = g_cacheUpToDate(self, edx);
        if (upToDate) g_bakeFromCache = true;
        return upToDate;
    }
    if (!g_cacheLogged) {
        g_cacheLogged = true;
        TMVS_LOG("engine: lightmap cache not used: the game bakes this map's light with the changed moon (and doesn't save it)");
    }
    return 0;
}

int __fastcall cacheSaveDetour(void* self, void* edx) {
    // Not g_moonMode: real night switched off during the map clears it (relightNight), and a save
    // after that would store the changed moon's bake as the map's own.
    if (g_moonBaked) return 0;
    // Nor a bake at a forced midnight: the cache's key ignores the light, and the moon's shadows
    // (the lightmap's sun mask, baked from the moon's direction) would come back on every later
    // load of the map by day: a day map without sun even after loading it again.
    if (g_bakedAtNight) {
        if (!g_cacheSaveLogged) {
            g_cacheSaveLogged = true;
            TMVS_LOG("engine: lightmap cache not saved: this map was lit at midnight (night sky), its day bake stays the cached one");
        }
        return 0;
    }
    return g_cacheSave(self, edx);
}

// EngineMoon, once per map load, before the scene (and with it the lightmap) is made: the
// lightmap is baked once, so the moon stays as decided here for the whole map.
void decideMoon(float dayTime, bool litAtNight) {
    g_moonMode = 0;
    g_moonApplied = false;
    g_moonBaked = false;
    g_moonLogged = false;
    g_cacheLogged = false;
    MoonLight moon;
    if (!g_moonAtLoad || !g_moonAtLoad(dayTime, litAtNight, moon) || moon.mode < 1 || moon.mode > 2) return;
    if (!g_setDov || !g_setBaseRgb || !g_cacheUpToDate || !g_cacheSave) {
        TMVS_LOG("engine: the moon can't be changed in this build (hooks missing), the game's moon stays");
        return;
    }
    const float len = sqrtf(moon.toward[0] * moon.toward[0] + moon.toward[1] * moon.toward[1] + moon.toward[2] * moon.toward[2]);
    if (!(len > 1e-4f && len < 1e4f)) return;
    for (int i = 0; i < 3; i++) g_moonTravel[i] = -moon.toward[i] / len;
    g_moonMode = moon.mode;
    g_moonBaked = true;
    if (moon.mode == 1)
        TMVS_LOG("engine: this map's moon shines from the black hole (towards %.3f %.3f %.3f)", -g_moonTravel[0], -g_moonTravel[1], -g_moonTravel[2]);
    else
        TMVS_LOG("engine: this map's moon is off (ambient and lamps stay)");
}

void __fastcall loadSceneDetour(void* self, void* edx) {
    const BYTE* decoration = static_cast<const BYTE*>(self);
    void* mood = readable(decoration + kDecorationMood, sizeof(void*)) ? *reinterpret_cast<void* const*>(decoration + kDecorationMood) : nullptr;
    float* time = mood && readable(static_cast<BYTE*>(mood) + kMoodDayTime, sizeof(float)) ? reinterpret_cast<float*>(static_cast<BYTE*>(mood) + kMoodDayTime) : nullptr;
    // A map's load (null: the editor changing the decoration, a menu scene).
    g_sceneChallenge = g_loadingChallenge;
    sunDiagEpoch(true, 0);
    // This load bakes the lightmap (or takes it from the cache) after the weather's jump below.
    g_bakeFromCache = false;
    g_cacheSaveLogged = false;
    if (!time || !(*time >= 0.0f && *time <= 1.0f)) {
        // Nothing of the last map carries over (its forced midnight, its time of day).
        g_weather = nullptr;
        g_nightForced = false;
        g_bakedAtNight = false;
        g_mapDayTime = -1.0f;
        decideMoon(-1.0f, false);
        g_loadScene(self, edx);
        return;
    }
    const float original = *time;
    g_mapDayTime = original;
    g_weather = nullptr; // the last map's (set again by the jumps of this load)
    g_nightForced = g_wantNight && g_wantNight(original);
    g_bakedAtNight = g_nightForced;
    TMVS_LOG("engine: map time of day %.3f%s", original, g_nightForced ? ", lit at midnight (night sky)" : "");
    if (g_nightForced) *time = 0.0f;
    decideMoon(original, g_nightForced);
    g_loadScene(self, edx);
    *time = original;
    g_weatherTime = original; // the load's jumps asked for the midnight forced above
}

void __fastcall tileHeightDetour(void* self, void* edx, float height) {
    InterlockedIncrement(&g_raceResets); // a new map
    g_tileHeight(self, edx, height);
    g_mapLoaded = true;
    g_seaLevel = height;
    if (height != -1.0f) TMVS_LOG("engine: sea level %.2f", height);
    else TMVS_LOG("engine: no sea on this map");
    hook::logMemory("at map load");
}

int g_loggedShadowMode = -2;

// CVisionViewportDx9's IDirect3DDevice9* (RenderFrameEnd calls its EndScene and Present through
// it: mov eax, [esi+0x9f8], call [vtable+0x44]; TMNF 0x009a46f4, TMUF 0x009a4474).
constexpr size_t kViewportDevice = 0x9f8;
void* g_frameViewport = nullptr; // the viewport of the frame that runs now (frameBeginDetour)

// The game's display settings from the launcher (CSystemConfigDisplay, the windowed or the
// fullscreen one), once: what the game itself spends its frame on.
void logDisplayConfig() {
    static bool logged = false;
    if (logged) return;
    logged = true;
    __try {
        const BYTE* config = *reinterpret_cast<const BYTE* const*>(rebase(g_build->systemConfig));
        if (!config) return;
        const BYTE* display = *reinterpret_cast<const BYTE* const*>(config + (*reinterpret_cast<const int*>(config + 0x20) ? 0x28 : 0x24));
        if (!display) return;
        const auto at = [display](size_t offset) { return *reinterpret_cast<const int*>(display + offset); };
        // Offsets from the class's parameter table (SMwParamInfos of CSystemConfigDisplay).
        TMVS_LOG("engine: game display config: ShaderQuality %d, Shadows %d, PostFxEnable %d (force bloom %d, colors %d, motion blur %d), "
                 "VertexProcess %d, ZClip %d (auto %d), GpuSync %d",
                 at(0x4c), at(0x54), at(0x68), at(0x74), at(0x6c), at(0x70), at(0x88), at(0x78), at(0x7c), at(0x8c));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        TMVS_LOG("engine: game display config not readable");
    }
}

// The engine's RenderFrameBegin itself, outside the mod's scope (the perf line's "frame start": with a
// "& Half" Cpu/Gpu synchro the game's wait for the GPU is in it). Called inside the detour's ModScope.
int frameBeginTimed(void* self, void* edx) {
    perfcpu::tracker().modLeave(perfcpu::now());
    const int result = g_frameBegin(self, edx);
    const int64_t now = perfcpu::now();
    perfcpu::tracker().point(perfcpu::Point::FrameBeginDone, now);
    perfcpu::tracker().modEnter(now); // the caller's ModScope leaves again
    return result;
}

int __fastcall frameBeginDetour(void* self, void* edx) {
    perfcpu::tracker().point(perfcpu::Point::FrameBeginEnter, perfcpu::now());
    perfcpu::ModScope mod;
    g_frameViewport = self;
    // CHmsViewport::m_Shadows lives at +0x248 (see CHmsViewport::RenderShadowsSet).
    int mode = *reinterpret_cast<const int*>(static_cast<const BYTE*>(self) + 0x248);
    if (g_forcedShadows >= 0 && mode != g_forcedShadows) {
        g_shadowsSet(self, edx, g_forcedShadows);
        mode = g_forcedShadows;
    }
    if (mode != g_loggedShadowMode) {
        g_loggedShadowMode = mode;
        TMVS_LOG("engine: shadow mode %d, shader level %u", mode,
                 static_cast<unsigned>(*reinterpret_cast<const unsigned short*>(rebase(g_build->shaderLevel))));
    }
    logDisplayConfig();
    g_engineFrames++;
    exportSoundsTick();
    {
        // Once a minute: what the memory checks cost (a system call each, readable()).
        static DWORD s_since = 0;
        static unsigned s_frames = 0;
        const DWORD now = GetTickCount();
        if (!s_since) s_since = now;
        s_frames++;
        if (now - s_since >= 60000) {
            const LONG queries = InterlockedExchange(&g_readableQueries, 0), hits = InterlockedExchange(&g_readableHits, 0);
            TMVS_LOG("perf: engine memory checks %.1f system calls a frame (%.0f answered from the frame's cache)",
                     static_cast<double>(queries) / s_frames, static_cast<double>(hits) / s_frames);
            s_since = now;
            s_frames = 0;
        }
    }
    if (g_callbacks.frameBegin) g_callbacks.frameBegin();
    return frameBeginTimed(self, edx);
}

void __fastcall cameraBeginDetour(void* self, void* edx, void* camera, void* clearDesc) {
    g_camera.camera = camera;
    g_camera.hasView = false;
    g_camera.hasProjection = false;
    // This camera's matrices, computed just before its begin (both paths); the next camera
    // computes its own.
    g_beginMatrices = g_lastViewSet && g_lastProjectionSet;
    if (g_beginMatrices) {
        g_beginView = g_lastView;
        g_beginProjection = g_lastProjection;
    }
    if (g_cameraDepth < kCameraDepth) g_cameraStack[g_cameraDepth] = camera;
    g_cameraDepth++;
    g_lastViewSet = g_lastProjectionSet = false;
    if (g_callbacks.cameraBegin) {
        perfcpu::ModScope mod;
        g_callbacks.cameraBegin(camera);
    }
    g_legacyOutsideProjection = nullptr; // ESWC: one computed before this begin belongs to this camera, not the next
    g_cameraBegin(self, edx, camera, clearDesc);
}

void __fastcall cameraEndDetour(void* self, void* edx, void* camera) {
    g_cameraEnd(self, edx, camera);
    if (g_cameraDepth > 0) g_cameraDepth--;
    if (g_callbacks.cameraEnd) {
        perfcpu::ModScope mod;
        g_callbacks.cameraEnd(camera, g_camera);
    }
}

// The camera rendering now (between its begin and end), null between cameras.
const void* renderingCamera() {
    return g_cameraDepth > 0 && g_cameraDepth <= kCameraDepth ? g_cameraStack[g_cameraDepth - 1] : nullptr;
}

void __fastcall overlayZonesDetour(void* self, void* edx, void* zones, int flags) {
    if (g_callbacks.overlayBegin) {
        perfcpu::ModScope mod;
        g_callbacks.overlayBegin();
    }
    // Always drawn: in some setups (camera effects, the editors) this pass also brings the 3D
    // view to the screen. The photo mode hides only the interface (applyInterfaceVisibility).
    g_overlayZones(self, edx, zones, flags);
    if (g_callbacks.overlayEnd) {
        perfcpu::ModScope mod;
        g_callbacks.overlayEnd();
    }
}

// The game's read-back of a video frame (CVisionViewportDx9::RenderFrameEnd, the same code in both
// builds): when DoShoot flagged the frame (+0x54c) and the stream is open (+0x554) it copies its
// colour surface to system memory (GetRenderTargetData: the GPU's whole frame must be done first,
// 4 bytes a pixel over the bus, 33 MB at 4K), converts it on the CPU into the bottom-up BGR buffer
// (CopySurfaceToImage) and hands that to VideoStreamWrite. With +0x150 set it spreads the three
// steps over three flagged frames by a global phase: 0 read-back, 1 convert, 2 write. When the
// mod hands over its own frame the game's pixels go nowhere: +0x150 and phase 2 for that one call
// skip straight to the write (aviVideoWriteDetour takes the mod's frame), both restored after.
// The .dds path (+0x558) and a frame without the stream are left alone.
constexpr size_t kViewportVideoAsync = 0x150;
constexpr size_t kViewportVideoFile = 0x160;   // CVisionVideoAvi*
constexpr size_t kViewportVideoAdd = 0x54c;    // VideoAddCurrentFrame
constexpr size_t kViewportVideoStream = 0x554; // the stream is open
constexpr size_t kViewportVideoDds = 0x558;
constexpr size_t kReadPhaseCheck = 0x322;      // mov dword ptr [phase], ebp (stream open)
volatile LONG* g_readPhase = nullptr;          // checked at install, null: never skipped
unsigned g_readbacksSkipped = 0;

bool skipGameReadback(void* viewport) {
    if (!g_readPhase || !g_videoFile.ownFrameReady) return false;
    BYTE* v = static_cast<BYTE*>(viewport);
    if (!readable(v + kViewportVideoAsync, kViewportVideoDds + sizeof(int) - kViewportVideoAsync)) return false;
    const auto at = [v](size_t offset) { return reinterpret_cast<int*>(v + offset); };
    if (*at(kViewportVideoAdd) == 0 || *at(kViewportVideoStream) == 0 || *at(kViewportVideoDds) != 0 || *at(kViewportVideoAsync) != 0 ||
        *g_readPhase != 0)
        return false;
    void* file = *reinterpret_cast<void**>(v + kViewportVideoFile);
    if (!file || !g_videoFile.ownFrameReady(file)) return false;
    *at(kViewportVideoAsync) = 1;
    *g_readPhase = 2;
    if (g_readbacksSkipped++ == 0)
        TMVS_LOG("engine: the game's read-back of its video frames skipped (GetRenderTargetData and the CPU conversion): the mod hands over its own");
    return true;
}

// The viewport's Cpu/Gpu synchro (SyncGpuInit, docs/performance.md): its ring of event queries is a
// CFastBuffer (count, data) whose count is GpuSync's frames + 1 (0: "None"), and 0x14 bytes after it
// the flag that moves the wait from RenderFrameEnd to the next RenderFrameBegin ("& Half").
// TMNF/TMUF 0x930 (SyncGpuWaitQuery 0x0098b890, flag read at RenderFrameEnd 0x009a47ff), ESWC 0x844
// (0x007f1fd0, flag 0x007e482b), Sunrise and Original 0x87c (0x006dcb30 / 0x006dbec0, flag 0x006cf6fb /
// 0x006cea55).
const void* g_syncViewport = nullptr; // the viewport of the last RenderFrameEnd
constexpr size_t kSyncFlagAfterRing = 0x14;

size_t syncRingOffset() {
    if (g_legacy) return g_legacy->game == legacy::Game::Eswc ? 0x844 : 0x87c;
    return g_build ? 0x930 : 0;
}

void __fastcall frameEndDetour(void* self, void* edx) {
    perfcpu::tracker().point(perfcpu::Point::FrameEndEnter, perfcpu::now());
    g_syncViewport = self;
    if (g_callbacks.frameEnd) {
        perfcpu::ModScope mod;
        g_callbacks.frameEnd();
    }
    // After the plugin's frameEnd: its frame for this write is finished by then.
    const bool skipped = skipGameReadback(self);
    // EndScene, Present (the mod's Present work in it) and the game's wait for the GPU.
    g_frameEnd(self, edx);
    perfcpu::tracker().point(perfcpu::Point::FrameEndDone, perfcpu::now());
    if (skipped) {
        *reinterpret_cast<int*>(static_cast<BYTE*>(self) + kViewportVideoAsync) = 0;
        *g_readPhase = 0; // the write wrapped it to 0 already
    }
}

// SHmsCameraLocation: +0x00 GmIso4 camera location, +0x60 GmMat4 driver view matrix.
void __fastcall viewMatrixDetour(void* self, void* edx, void* location) {
    g_viewMatrix(self, edx, location);
    const BYTE* base = static_cast<const BYTE*>(location);
    memcpy(g_camera.location, base, sizeof(g_camera.location));
    memcpy(&g_camera.view, base + 0x60, sizeof(Matrix4));
    g_camera.hasView = true;
    memcpy(&g_lastView, base + 0x60, sizeof(Matrix4)); // what SetTransform(D3DTS_VIEW) gets
    g_lastViewSet = true;
}

// The game's supersampling sample this camera is being rendered for (index, count), false when
// it has none. The projection is computed after CHmsCamera::ZClipCompute and before the render's
// RenderCameraBegin (RenderCameraNormal, TransformStackCameraPush), so the fields are those of
// the render about to start.
bool gameSampleOf(const void* camera, int& index, int& count) {
    const BYTE* c = static_cast<const BYTE*>(camera);
    if (!c || !readable(c + kCameraSuperSample, 5 * sizeof(int))) return false;
    const int* s = reinterpret_cast<const int*>(c + kCameraSuperSample);
    if (s[0] == 0 || s[3] < 1 || s[4] < 1 || s[3] > 11 || s[4] > 11 || s[1] < 0 || s[2] < 0 || s[1] >= s[3] || s[2] >= s[4]) return false;
    index = s[2] * s[3] + s[1];
    count = s[3] * s[4];
    return true;
}

// The lens offset on a perspective projection (after zoom, tiles and jitter, so with their
// scale). D3D row vectors, clip = [x y z 1] P, view space z forward in metres (P23 = 1 makes
// w = z). The eye moved by a and the image re-aimed so the plane z = F stays put means
// x -> x + a.x (z / F - 1), y likewise: row 2 gains (a.x row 0 + a.y row 1) / F, row 3 loses
// a.x row 0 + a.y row 1. Every column, so nothing is assumed about the other terms.
void applyLens(float* m, const void* camera) {
    int index = -1, count = 0;
    g_gameSample[0] = -1;
    g_gameSample[1] = 0;
    const bool game = gameSampleOf(camera, index, count);
    if (game) {
        g_gameSample[0] = index;
        g_gameSample[1] = count;
    }
    g_lensUsed = -1;
    if (g_lensCount <= 0 || !(g_lensFocus > 0.0f)) return;
    const int entry = game ? index % g_lensCount : static_cast<int>(g_lensRenders++ % static_cast<unsigned>(g_lensCount));
    const float ax = g_lensXY[entry][0], ay = g_lensXY[entry][1];
    g_lensUsed = entry;
    if (ax == 0.0f && ay == 0.0f) return;
    if (!g_loggedLens) {
        g_loggedLens = true;
        TMVS_LOG("engine: lens offsets on the main camera's projection (%d of them, focus %.2f m, %s)", g_lensCount, g_lensFocus,
                 game ? "one per sample of the game's supersampling" : "one per render in turn");
    }
    float* p = m + 16;
    for (int c = 0; c < 4; c++) {
        const float shift = ax * p[c] + ay * p[4 + c];
        p[8 + c] += shift / g_lensFocus;
        p[12 + c] -= shift;
        m[c * 4 + 2] = p[8 + c]; // the engine's GmMat4 (the transpose) at m[0]
        m[c * 4 + 3] = p[12 + c];
    }
}

// SHmsCameraProjection: +0x00 GmMat4 projection, +0x40 transposed copy. `main`: the projection of
// the camera the plugin shades (`camera`: that CHmsCamera, null when unknown).
void adjustProjection(float* m, bool main, const void* camera) {
    // TAA jitter: shift the image by a fraction of a pixel. In D3D's row-vector form P20/P21
    // move x/y in NDC. The struct holds the matrix transposed first (P20 at [0][2]), then
    // in D3D's own layout. Perspective only (shadow maps are orthographic).
    if (main && !g_loggedMainProjection && (g_zoom > 1.0f || g_tile[0] != 1.0f)) {
        g_loggedMainProjection = true;
        TMVS_LOG("engine: photo zoom / tiles on the main camera's projection");
    }
    // Photo zoom: NDC scaled about the centre (x' = zoom x), so P00, P20 and P11, P21.
    if (main && g_zoom > 1.0f && m[14] == 1.0f && m[16 + 11] == 1.0f) {
        m[0] *= g_zoom;
        m[2] *= g_zoom;
        m[5] *= g_zoom;
        m[6] *= g_zoom;
        m[16 + 0] *= g_zoom;
        m[16 + 8] *= g_zoom;
        m[16 + 5] *= g_zoom;
        m[16 + 9] *= g_zoom;
    }
    // Hi-res photo tile: zoom in on one part of the view (x' = scale x + offset in NDC).
    if (main && (g_tile[0] != 1.0f || g_tile[1] != 1.0f) && m[14] == 1.0f && m[16 + 11] == 1.0f) {
        m[0] *= g_tile[0];
        m[2] = m[2] * g_tile[0] + g_tile[2];
        m[5] *= g_tile[1];
        m[6] = m[6] * g_tile[1] + g_tile[3];
        m[16 + 0] *= g_tile[0];
        m[16 + 8] = m[16 + 8] * g_tile[0] + g_tile[2];
        m[16 + 5] *= g_tile[1];
        m[16 + 9] = m[16 + 9] * g_tile[1] + g_tile[3];
    }
    if ((g_jitter[0] != 0.0f || g_jitter[1] != 0.0f) && m[14] == 1.0f && m[16 + 11] == 1.0f) {
        m[2] += g_jitter[0];
        m[6] += g_jitter[1];
        m[16 + 8] += g_jitter[0];
        m[16 + 9] += g_jitter[1];
    }
    if (main && m[14] == 1.0f && m[16 + 11] == 1.0f) applyLens(m, camera);
    // The D3D layout, as the header says (m[0] holds the engine's GmMat4, its transpose).
    memcpy(&g_camera.projection, m + 16, sizeof(Matrix4));
    g_camera.hasProjection = true;
    memcpy(&g_lastProjection, m + 16, sizeof(Matrix4)); // the D3D layout SetTransform(D3DTS_PROJECTION) gets
    g_lastProjectionSet = true;
}

void __fastcall projectionDetour(void* self, void* edx, void* projection, const void* frustum, void* camera) {
    g_projection(self, edx, projection, frustum, camera);
    adjustProjection(static_cast<float*>(projection), camera && camera == g_mainCamera, camera);
}

// The 2006 engine: (projection, frustum), no camera: the camera rendering now is its camera
// (g_cameraStack). One computed outside every camera (a texture render's, before its begin) is never
// the main one.
using LegacyProjectionFn = void(__fastcall*)(void*, void*, void*, const void*);
LegacyProjectionFn g_legacyProjection = nullptr;

// The photo zoom never reached the main camera in ESWC (my test, 2026-11-09: no "photo zoom"
// line in the log), so its projection may be computed before its begin, outside every camera.
// The projection struct computed last outside a camera is taken as the main camera's when that
// camera begins (setMainCamera); from then on the same struct counts as the main one.
int g_legacyProjectionLogs = 0;

void __fastcall legacyProjectionDetour(void* self, void* edx, void* projection, const void* frustum) {
    g_legacyProjection(self, edx, projection, frustum);
    const void* camera = renderingCamera();
    if (!camera) g_legacyOutsideProjection = projection;
    const bool main = (camera && camera == g_mainCamera) || (projection && projection == g_legacyMainProjection);
    const float* m = static_cast<const float*>(projection);
    // Diagnosis: the first calls while zoomed, with what decided "main".
    if (g_zoom > 1.0f && g_legacyProjectionLogs < 24) {
        g_legacyProjectionLogs++;
        TMVS_LOG("engine (%s): projection %p frustum %p, camera %p (depth %d), main camera %p, main struct %p -> %s; m14 %.3f m27 %.3f", g_legacy->tag,
                 projection, frustum, camera, g_cameraDepth, g_mainCamera, g_legacyMainProjection, main ? "main" : "other", m[14], m[16 + 11]);
    }
    adjustProjection(static_cast<float*>(projection), main, nullptr);
}

void legacyPoll();
void legacyCensusMap(const void* challenge, const char* why);
void legacyCensusLightsTick();
void legacyCensusSummary();
bool installLegacyDrawHooks(const LegacyEngine& e);

const void* g_legacyViewport = nullptr; // the viewport whose frame runs (for the video flags)

int __fastcall legacyFrameBeginDetour(void* self, void* edx) {
    perfcpu::tracker().point(perfcpu::Point::FrameBeginEnter, perfcpu::now());
    perfcpu::ModScope mod;
    g_legacyViewport = self;
    g_cameraDepth = 0; // nothing renders between frames
    g_engineFrames++;
    legacyPoll(); // the race, its car and the map, before the plugin's frame begins
    if (g_callbacks.frameBegin) g_callbacks.frameBegin();
    // LegacyMaterials (set by the plugin's frameBegin just now): the draw hooks, between two frames.
    if ((g_legacyMaterialsWanted || g_legacyDrawsWanted) && !g_legacyDrawHooksTried) installLegacyDrawHooks(*g_legacy);
    if (g_censusLogging) legacyCensusLightsTick();
    return frameBeginTimed(self, edx);
}

// The older games read the keyboard's buffered key presses too, as TMNF does (getDeviceDataDetour): only
// their state read was held back, so Backspace in a text field of the menu still restarted the race in
// Nations ESWC (my test 2026-12-04). Their DirectInput device sits elsewhere in their input port, so the
// hook goes on dinput8's device class itself: a keyboard of our own is made once, only to reach the
// class's GetDeviceData (one table for the ANSI interface, one for the wide one, shared by every device
// of the game), and released at once. Each device is asked once whether it is a keyboard.
using DiCreateFn = HRESULT(WINAPI*)(HINSTANCE, DWORD, const GUID&, void**, void*);
using DiCreateDeviceFn = HRESULT(__stdcall*)(void*, const GUID&, void**, void*);
using DiCapsFn = HRESULT(__stdcall*)(void*, void*);
using DiReleaseFn = ULONG(__stdcall*)(void*);
GetDeviceDataFn g_legacyGetDeviceData[2] = {};
void* volatile g_legacyKeyboard = nullptr;
void* volatile g_legacyOtherDevices[8] = {};

bool legacyIsKeyboard(void* device) {
    if (device == g_legacyKeyboard) return true;
    for (void* d : g_legacyOtherDevices)
        if (d == device) return false;
    DWORD caps[11] = {sizeof(caps)}; // DIDEVCAPS: dwSize, dwFlags, dwDevType, ...
    const auto getCaps = reinterpret_cast<DiCapsFn>((*reinterpret_cast<void***>(device))[3]);
    if (SUCCEEDED(getCaps(device, caps)) && (caps[2] & 0xff) == 0x13 /* DI8DEVTYPE_KEYBOARD */) {
        g_legacyKeyboard = device;
        return true;
    }
    for (auto& d : g_legacyOtherDevices) {
        if (!d) {
            d = device;
            break;
        }
    }
    return false;
}

template <int I>
HRESULT __stdcall legacyGetDeviceDataDetour(void* self, DWORD objectSize, void* data, DWORD* inOut, DWORD flags) {
    const HRESULT hr = g_legacyGetDeviceData[I](self, objectSize, data, inOut, flags);
    if (SUCCEEDED(hr) && inOut && *inOut && data && !(flags & 1 /* DIGDD_PEEK */) && keyboardBlocked() && legacyIsKeyboard(self)) {
        const DWORD before = *inOut;
        *inOut = keys::keyEventsFilter(data, objectSize, before);
        if (*inOut != before) InterlockedExchangeAdd(&g_droppedKeyDowns, static_cast<LONG>(before - *inOut));
    }
    return hr;
}

int hookLegacyKeyboardClass(DiCreateFn create) {
    static const GUID kInterfaces[2] = {{0xBF798030, 0x483A, 0x4DA2, {0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00}},  // IDirectInput8A
                                        {0xBF798031, 0x483A, 0x4DA2, {0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00}}}; // IDirectInput8W
    static const GUID kSysKeyboard = {0x6F1D2B61, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
    void* const detours[2] = {reinterpret_cast<void*>(&legacyGetDeviceDataDetour<0>), reinterpret_cast<void*>(&legacyGetDeviceDataDetour<1>)};
    int hooked = 0;
    __try {
        for (int i = 0; i < 2; ++i) {
            void* di = nullptr;
            if (FAILED(create(GetModuleHandleW(nullptr), 0x0800, kInterfaces[i], &di, nullptr)) || !di) continue;
            void* device = nullptr;
            const auto createDevice = reinterpret_cast<DiCreateDeviceFn>((*reinterpret_cast<void***>(di))[3]);
            if (SUCCEEDED(createDevice(di, kSysKeyboard, &device, nullptr)) && device) {
                void** slot = &(*reinterpret_cast<void***>(device))[10];
                DWORD old = 0;
                if (*slot != detours[0] && *slot != detours[1] && VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) {
                    g_legacyGetDeviceData[i] = reinterpret_cast<GetDeviceDataFn>(*slot);
                    *slot = detours[i];
                    VirtualProtect(slot, sizeof(void*), old, &old);
                    hooked++;
                }
                reinterpret_cast<DiReleaseFn>((*reinterpret_cast<void***>(device))[2])(device);
            }
            reinterpret_cast<DiReleaseFn>((*reinterpret_cast<void***>(di))[2])(di);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
    return hooked;
}

// Once, from the game's first keyboard read (its thread, DirectInput up).
void hookLegacyKeyboardData() {
    static bool s_tried = false;
    if (s_tried) return;
    s_tried = true;
    const HMODULE dinput = GetModuleHandleW(L"dinput8.dll");
    const auto create = dinput ? reinterpret_cast<DiCreateFn>(GetProcAddress(dinput, "DirectInput8Create")) : nullptr;
    const int hooked = create ? hookLegacyKeyboardClass(create) : -2;
    if (hooked > 0)
        TMVS_LOG("keys: the keyboard's buffered key events hooked too (menu text fields hold back Backspace, Enter, Delete)");
    else
        TMVS_LOG("keys: the keyboard's buffered key events not hooked (%d): Backspace in a menu text field may reach the game", hooked);
}

using ReadInputResultFn = int(__cdecl*)(void*, void*, unsigned long);
ReadInputResultFn g_legacyReadInput = nullptr;

int __cdecl legacyReadInputDetour(void* port, void* state, unsigned long size) {
    if (size == 256) hookLegacyKeyboardData();
    const int result = g_legacyReadInput(port, state, size);
    if (state && size == 256 && keyboardBlocked()) memset(state, 0, 256);
    if (g_swallowEscape) {
        if (GetAsyncKeyState(VK_ESCAPE) < 0) {
            if (state && size == 256) static_cast<BYTE*>(state)[0x01] = 0; // DIK_ESCAPE (filled or zeroed, either way)
        } else {
            g_swallowEscape = false;
        }
    }
    return result;
}

// --- The 2006 engine: the race, its local player and car, the map --------------------------------
// The game's own objects, read once a frame at RenderFrameBegin (the game's thread, between its
// updates): nothing is called and nothing written, Hide car excepted (legacyHideCars). The offsets are
// the game's LegacyEngine (from the classes' reflection tables and the code that uses them). Every
// object is told by its class before it is read: each class has exactly one vtable, whose slot 2
// (GetMwClassId) is `mov eax, <class id>; ret`; the ids are the same in the three games.
struct LegacyClass {
    DWORD id;
    const char* name;
};
constexpr LegacyClass kLegacyGame = {0x24001000, "CTrackMania"};
constexpr LegacyClass kLegacyChallenge = {0x24003000, "CConstructionChallenge"};
constexpr LegacyClass kLegacyReplayEditor = {0x2405d000, "CConstructionEditorReplay"};
// CTrackManiaEditorPuzzle (not in the reflection; `mov eax, 0x24017000; ret` in all three exes): the game keeps
// one in the app's Editor slot through every campaign solo race (census 2026-11-12, all three games). With a
// race of its own running it is that race, not the map editor (as Horizon host 65e17ad).
constexpr DWORD kLegacyEditorPuzzle = 0x24017000;
constexpr LegacyClass kLegacyClipViewer = {0x2408a000, "CCtnMediaClipViewer"}; // ESWC only
constexpr LegacyClass kLegacyGhost = {0x2401b000, "CConstructionGhost"};
constexpr LegacyClass kLegacyInfo = {0x24036000, "CTrackManiaPlayerInfo"};
constexpr LegacyClass kLegacyPlayer = {0x24031000, "CTrackManiaPlayer"};
// The car, one class for every environment (the other CSceneToyVehicle* classes are its data).
constexpr LegacyClass kLegacyCar = {0x0a103000, "CSceneToyVehicleTrackMania"};
// The race classes (every class deriving from CTrackManiaRace; solo: from CTrackManiaRace1P, and the
// hot seat).
struct LegacyRaceClass {
    LegacyClass c;
    bool solo;
};
constexpr LegacyRaceClass kLegacyRaces[] = {
    {{0x24014000, "CTrackManiaRace"}, false},          {{0x24018000, "CTrackManiaRace1P"}, true},
    {{0x24079000, "CTrackManiaRace1PCrazy"}, true},   {{0x24078000, "CTrackManiaRace1PGhosts"}, true},
    {{0x24055000, "CTrackManiaRace1PSpecial"}, true}, {{0x24042000, "CTrackManiaRace2PTurnBased"}, true},
    {{0x24044000, "CTrackManiaRaceNet"}, false},       {{0x24056000, "CTrackManiaRaceNetLaps"}, false},
    {{0x24037000, "CTrackManiaRaceNetRounds"}, false}, {{0x24045000, "CTrackManiaRaceNetTimeAttack"}, false}};
constexpr DWORD kLegacyTreeVisible = 8;
constexpr DWORD kLegacyStateRunning = 1, kLegacyStateFinished = 2; // the info's RaceState (0 before the start)

bool g_legacyShadowSetters = false;

// What the game runs, as read this frame (plain data: read inside __try).
struct LegacyState {
    void* game = nullptr;
    void* challenge = nullptr;
    void* race = nullptr;
    int raceKind = -1;               // index in kLegacyRaces
    DWORD otherRace = 0;             // a race object of no known class (its class id, for the log)
    DWORD editor = 0;                // the app's editor's class id (0 none)
    bool replayEditor = false;
    bool puzzleRace = false;         // the editor is the puzzle editor a race runs under: the race, not an editor
    bool clipViewer = false;         // a replay plays (watched or shot; ESWC's app clip viewer)
    bool replayPlays = false;        // a ghost of the open replay replays, no race, no replay editor (Sunrise, Original: watched)
    const void* replayMobil = nullptr; // that ghost's ReplayMobil, with or without a race (legacyReplayUnderRace)
    DWORD clock = 0, starts = 0, respawns = 0;
    void* info = nullptr;            // the local player's
    DWORD infoStart = 0, infoState = 0, infoRespawns = 0;
    void* player = nullptr;
    void* car = nullptr;
};
LegacyState g_legacyState;
DWORD g_legacyClockTick = 0; // when the race's clock last moved (0: not since the race appeared)
char g_legacyMapUid[32] = {}; // the game's tag ("eswc") and a hash of the map's name ("" none)

// The class id of a 2006 engine object, 0 none (inside __try).
DWORD legacyClassId(const void* nod) {
    if (!nod) return 0;
    const uintptr_t* table = *static_cast<const uintptr_t* const*>(nod);
    const BYTE* getId = reinterpret_cast<const BYTE*>(table[2]);
    return getId[0] == 0xb8 && getId[5] == 0xc3 ? *reinterpret_cast<const DWORD*>(getId + 1) : 0;
}

bool legacyIs(const void* nod, const LegacyClass& c) {
    return nod && legacyClassId(nod) == c.id;
}

// The class or one it derives from (inside __try). The 2006 engine's IsA is the vtable's slot 3, one compare per
// class up the chain: mov eax, [esp+4]; then for each, cmp eax, id; jne +8; mov eax, 1; ret 4 (15 bytes), the
// last one (CMwNod) with sete. Read, never called. My RE 2026-12-09: CTrackManiaReplayRecord (0x2407e000, a replay
// from My Replays on Sunrise; its IsA Sunrise 0x00785b60, Original 0x007849d0, ESWC 0x00664450) says 0x2407e000,
// then CConstructionReplayRecord 0x2403f000, then CMwNod: the subclass, its members where the parent has them.
bool legacyIsKind(const void* nod, DWORD id) {
    if (!nod) return false;
    if (legacyClassId(nod) == id) return true;
    const uintptr_t* table = *static_cast<const uintptr_t* const*>(nod);
    const BYTE* p = reinterpret_cast<const BYTE*>(table[3]);
    return p && misc::minimap::legacyIsaHas(p, id);
}

template <typename T> T legacyAt(const void* p, size_t offset) {
    return *reinterpret_cast<const T*>(static_cast<const BYTE*>(p) + offset);
}

// The GmIso4 the car is drawn with (see LegacyEngine), or null. Inside __try.
const float* legacyLocation(const void* car) {
    const LegacyEngine& e = *g_legacy;
    const BYTE* item = legacyAt<const BYTE*>(car, e.mobilItem);
    if (!item || legacyAt<DWORD>(item, e.itemCorpora) == 0) return nullptr;
    const BYTE* const* corpora = legacyAt<const BYTE* const*>(item, e.itemCorpora + 4);
    if (!corpora || !corpora[0]) return nullptr;
    const float* iso = reinterpret_cast<const float*>(corpora[0] + e.corpusLocation);
    for (int i = 0; i < 12; i++) {
        if (!(fabsf(iso[i]) < 1e5f)) return nullptr;
    }
    return iso;
}

// The car's location, held over short gaps (2.0). On Sunrise the read failed every other few frames
// while driving (tmvs-sunrise.log: "neon trail follows the car nowhere" and back, 30 times within a
// second): the headlights of Horror went on and off, the trail broke. A read that fails for the same
// car is answered with the last good one for up to 250 ms. Inside __try.
const float* legacyLocationHeld(const void* car) {
    static float s_iso[12] = {};
    static const void* s_car = nullptr;
    static DWORD s_tick = 0;
    static unsigned s_held = 0;
    static bool s_logged = false;
    const float* iso = legacyLocation(car);
    if (iso) {
        memcpy(s_iso, iso, sizeof(s_iso));
        s_car = car;
        s_tick = tickStamp();
        return iso;
    }
    if (!car || car != s_car || !s_tick || GetTickCount() - s_tick > 250) return nullptr;
    if (++s_held == 120 && !s_logged) {
        s_logged = true;
        TMVS_LOG("engine (%s): the car's location was not readable in 120 reads so far: the last one held over each gap (up to 250 ms)",
                 g_legacy->tag);
    }
    return s_iso;
}

// A replay watched without the replay editor: Sunrise and Original play it with no race and no clip viewer I
// know (my Original test 2026-12-09: a replay from the replay list, the minimap never on screen). It plays when a
// ghost of the open replay (CConstructionGame::ReplayRecord's Ghosts) replays: CGameGhost's core callback (+0x5c,
// an object whose +0x1c is the function, +0x20 the ghost) holds the replay tick and the ghost, and the ghost has its
// ReplayMobil (static RE 2026-12-08, the Horizon host's client-common/legacyreplay.h: the replay start stores the
// callback, the ghost's stop clears it; recording my own run holds another function). The tick (ESWC 0x009e3140,
// Sunrise 0x00521270, Original 0x00520d10) is checked by its first bytes (push esi; mov esi, ecx; mov ecx, [core];
// mov eax, [ecx+14h]) before it is compared with. Inside __try.
constexpr size_t kLegacyGhostCallback = 0x5c, kLegacyCallbackFunction = 0x1c, kLegacyCallbackObject = 0x20;
uintptr_t legacyReplayTick() {
    static uintptr_t s_tick = 0;
    static bool s_checked = false;
    if (s_checked) return s_tick;
    s_checked = true;
    const uintptr_t link = g_legacy->game == legacy::Game::Eswc ? 0x009e3140 : g_legacy->game == legacy::Game::Sunrise ? 0x00521270 : 0x00520d10;
    const uintptr_t tick = rebase(link);
    static const BYTE kHead[] = {0x56, 0x8b, 0xf1, 0x8b, 0x0d}, kNext[] = {0x8b, 0x41, 0x14};
    const BYTE* code = reinterpret_cast<const BYTE*>(tick);
    if (readable(code, 12) && memcmp(code, kHead, sizeof(kHead)) == 0 && memcmp(code + 9, kNext, sizeof(kNext)) == 0) s_tick = tick;
    TMVS_LOG("engine (%s): the ghosts' replay tick at %08x %s", g_legacy->tag, static_cast<unsigned>(tick),
             s_tick ? "is the code I read: a watched replay is found by its ghosts" : "is not the code I read: a watched replay only in the replay editor");
    return s_tick;
}

// One ghost of the open replay: its ReplayMobil when it replays (null: it doesn't, or isn't readable). A ghost
// that can't be read is skipped, not the whole state (its own __try).
const void* legacyGhostReplays(const LegacyEngine& e, const BYTE* const* ghosts, uint32_t i, uintptr_t tick) {
    __try {
        const BYTE* ghost = ghosts[i];
        if (!legacyIs(ghost, kLegacyGhost)) return nullptr;
        const BYTE* callback = legacyAt<const BYTE*>(ghost, kLegacyGhostCallback);
        const void* mobil = legacyAt<const void*>(ghost, e.ghostMobil);
        if (callback && legacyAt<uintptr_t>(callback, kLegacyCallbackFunction) == tick && legacyAt<const void*>(callback, kLegacyCallbackObject) == ghost && mobil)
            return mobil;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return nullptr;
}

// The ReplayMobil of the first ghost of the open replay that replays (null: none).
const void* legacyGhostsReplay(const LegacyEngine& e, const void* game) {
    const uintptr_t tick = legacyReplayTick();
    if (!tick) return nullptr;
    const void* record = legacyAt<const void*>(game, e.minimap.gameReplayRecord);
    if (!legacyIsKind(record, 0x2403f000)) return nullptr; // CConstructionReplayRecord (My Replays': CTrackManiaReplayRecord)
    const uint32_t count = legacyAt<uint32_t>(record, e.minimap.recordGhosts);
    const BYTE* const* ghosts = legacyAt<const BYTE* const*>(record, e.minimap.recordGhosts + 4);
    if (!ghosts || count == 0 || count > 64) return nullptr;
    for (uint32_t i = 0; i < count; i++) {
        if (const void* mobil = legacyGhostReplays(e, ghosts, i, tick)) return mobil;
    }
    return nullptr;
}

// For the log when a map shows no replay a while after it loaded: what the open replay's chain held, each read
// guarded (my Sunrise test 2026-12-09: a My Replays replay with inputs played, the Horizon host's input display found
// its ghost replaying, the minimap never saw it).
void legacyDescribeReplay(const LegacyEngine& e, const LegacyState& s, char* out, size_t size) {
    out[0] = '\0';
    size_t n = 0;
    const auto add = [&](const char* format, auto... args) {
        if (n < size) n += static_cast<size_t>(std::max(0, snprintf(out + n, size - n, format, args...)));
    };
    const uintptr_t tick = legacyReplayTick();
    __try {
        const void* game = s.game;
        add("game %p, map %p (class %08lx), editor %08lx, race %p, replay tick %08x", game, s.challenge,
            static_cast<unsigned long>(legacyClassId(game ? legacyAt<const void*>(game, e.gameChallenge) : nullptr)),
            static_cast<unsigned long>(s.editor), s.race, static_cast<unsigned>(tick));
        if (!game) return;
        const void* record = legacyAt<const void*>(game, e.minimap.gameReplayRecord);
        add("; replay record %p class %08lx (%s)", record, static_cast<unsigned long>(legacyClassId(record)),
            legacyIsKind(record, 0x2403f000) ? "a CConstructionReplayRecord" : "not a CConstructionReplayRecord");
        if (!record) return;
        const uint32_t count = legacyAt<uint32_t>(record, e.minimap.recordGhosts);
        const BYTE* const* ghosts = legacyAt<const BYTE* const*>(record, e.minimap.recordGhosts + 4);
        add(", %u ghosts at %p", count, ghosts);
        for (uint32_t i = 0; ghosts && i < count && i < 4; i++) {
            const BYTE* ghost = ghosts[i];
            const BYTE* callback = ghost ? legacyAt<const BYTE*>(ghost, kLegacyGhostCallback) : nullptr;
            add(" [ghost %p class %08lx callback %p", ghost, static_cast<unsigned long>(legacyClassId(ghost)), callback);
            if (callback)
                add(" function %08x object %s", static_cast<unsigned>(legacyAt<uintptr_t>(callback, kLegacyCallbackFunction)),
                    legacyAt<const void*>(callback, kLegacyCallbackObject) == ghost ? "the ghost" : "another");
            add(" mobil %p start %d]", ghost ? legacyAt<const void*>(ghost, e.ghostMobil) : nullptr, ghost ? legacyAt<int>(ghost, 0x60) : 0);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        add(" (not readable from here)");
    }
}

bool legacyRead(LegacyState& s) {
    s = LegacyState();
    const LegacyEngine& e = *g_legacy;
    __try {
        void* game = *reinterpret_cast<void* const*>(rebase(e.gamePointer));
        if (!legacyIs(game, kLegacyGame)) return true;
        s.game = game;
        void* challenge = legacyAt<void*>(game, e.gameChallenge);
        if (legacyIs(challenge, kLegacyChallenge)) s.challenge = challenge;
        void* editor = legacyAt<void*>(game, e.gameEditor);
        s.editor = legacyClassId(editor);
        s.replayEditor = s.editor == kLegacyReplayEditor.id;
        s.clipViewer = e.gameClipViewer && legacyIs(legacyAt<void*>(game, e.gameClipViewer), kLegacyClipViewer);
        void* race = legacyAt<void*>(game, e.gameRace);
        // A ghost of the open replay that replays: watched without a race (the replay list's Autosaves); under a race
        // (Sunrise's My Replays with inputs, my test 2026-12-09) only as legacyReplayUnderRace says.
        // (Without the app's map too: the ghost replaying with the replay tick is the proof.)
        if (!s.replayEditor && !s.clipViewer) s.replayMobil = legacyGhostsReplay(e, game);
        if (!race) s.replayPlays = s.replayMobil != nullptr;
        if (!race) return true;
        const DWORD raceId = legacyClassId(race);
        for (int k = 0; k < static_cast<int>(sizeof(kLegacyRaces) / sizeof(kLegacyRaces[0])); k++) {
            if (raceId == kLegacyRaces[k].c.id) s.raceKind = k;
        }
        if (s.raceKind < 0 || legacyAt<void*>(race, e.raceGame) != game) {
            s.raceKind = -1;
            s.otherRace = raceId ? raceId : 1;
            return true;
        }
        s.race = race;
        s.clock = legacyAt<DWORD>(race, e.raceClock);
        if (e.raceStarts) s.starts = legacyAt<DWORD>(race, e.raceStarts);
        if (e.raceRespawns) s.respawns = legacyAt<DWORD>(race, e.raceRespawns);
        const void* network = legacyAt<const void*>(game, e.gameNetwork);
        if (!network) return true;
        void* const* infos = legacyAt<void* const*>(network, e.networkInfos);
        void* info = infos ? infos[0] : nullptr;
        if (!legacyIs(info, kLegacyInfo) || legacyAt<int>(info, e.infoPlayerType) != 0) return true;
        s.info = info;
        s.infoStart = legacyAt<DWORD>(info, e.infoStart);
        s.infoState = legacyAt<DWORD>(info, e.infoState);
        if (e.infoRespawns) s.infoRespawns = legacyAt<DWORD>(info, e.infoRespawns);
        void* player = legacyAt<void*>(info, e.infoPlayer);
        if (!legacyIs(player, kLegacyPlayer) || legacyAt<void*>(player, e.playerInfo) != info) return true;
        s.player = player;
        void* car = legacyAt<void*>(player, e.playerMobil);
        if (legacyIs(car, kLegacyCar) && legacyLocationHeld(car)) s.car = car;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        s = LegacyState();
        return false;
    }
}

// The race's local car while the race runs (its clock moved within 300 ms: not in the menu, not
// paused), else null.
const void* legacyRunningCar() {
    // A poll that didn't find the car (its location not readable that frame, legacyLocationHeld) between
    // two that did: the same car for up to 250 ms, so its lamps and trail don't blink (2.0).
    static const void* s_last = nullptr;
    static DWORD s_lastTick = 0;
    if (!g_legacyClockTick || GetTickCount() - g_legacyClockTick > 300) return nullptr;
    if (g_legacyState.car) {
        s_last = g_legacyState.car;
        s_lastTick = tickStamp();
        return g_legacyState.car;
    }
    return s_last && g_legacyState.race && GetTickCount() - s_lastTick <= 250 ? s_last : nullptr;
}

// A replay that plays under a race (Sunrise's My Replays with inputs: a race appears with it, my test 2026-12-09) and
// isn't a run of the player's (misc::minimap::legacyReplayUnderRace): the race's car is the replaying ghost's or none.
bool legacyOnlineRace(const LegacyState& s) {
    return s.race && s.raceKind >= 0 && strstr(kLegacyRaces[s.raceKind].c.name, "RaceNet") != nullptr;
}
bool legacyReplayInRace() {
    const LegacyState& s = g_legacyState;
    if (!s.race || !s.replayMobil) return false;
    const void* car = legacyRunningCar();
    if (!car) car = s.car;
    return misc::minimap::legacyReplayUnderRace(reinterpret_cast<uintptr_t>(s.replayMobil), legacyOnlineRace(s), reinterpret_cast<uintptr_t>(car),
                                                s.info && s.infoState == kLegacyStateRunning);
}

// The cars of the race now: its players' and, in solo, the best and the current run's ghost.
// Inside __try.
int legacyCars(const LegacyState& s, void** out, int max) {
    const LegacyEngine& e = *g_legacy;
    int n = 0;
    auto add = [&](void* car) {
        if (!legacyIs(car, kLegacyCar)) return;
        for (int i = 0; i < n; i++) {
            if (out[i] == car) return;
        }
        if (n < max) out[n++] = car;
    };
    if (!s.race) return 0;
    const DWORD count = legacyAt<DWORD>(s.race, e.racePlayers);
    void* const* players = legacyAt<void* const*>(s.race, e.racePlayers + 4);
    for (DWORD i = 0; players && i < count && i < 64; i++) {
        if (legacyIs(players[i], kLegacyPlayer)) add(legacyAt<void*>(players[i], e.playerMobil));
    }
    if (kLegacyRaces[s.raceKind].solo) {
        const size_t ghosts[2] = {e.raceBestGhost, e.raceCurrentGhost};
        for (size_t offset : ghosts) {
            void* ghost = legacyAt<void*>(s.race, offset);
            if (legacyIs(ghost, kLegacyGhost)) add(legacyAt<void*>(ghost, e.ghostMobil));
        }
    }
    return n;
}

int legacyCarsSafe(const LegacyState& s, void** out, int max) {
    __try {
        return legacyCars(s, out, max);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// A car's tree flags and its item (see LegacyEngine::treeFlags), null when unreadable.
DWORD* legacyTreeFlags(void* car, BYTE** item) {
    const LegacyEngine& e = *g_legacy;
    __try {
        BYTE* it = *reinterpret_cast<BYTE**>(static_cast<BYTE*>(car) + e.mobilItem);
        if (!it) return nullptr;
        BYTE* corpus = *reinterpret_cast<BYTE**>(it + e.itemMainCorpus);
        BYTE* tree = corpus ? *reinterpret_cast<BYTE**>(corpus + e.corpusTree) : nullptr;
        if (!tree) return nullptr;
        *item = it;
        DWORD* flags = reinterpret_cast<DWORD*>(tree + e.treeFlags);
        volatile DWORD probe = *flags;
        (void)probe;
        return flags;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

bool legacySetBit(DWORD* flags, bool on) {
    __try {
        *flags = on ? (*flags | kLegacyTreeVisible) : (*flags & ~kLegacyTreeVisible);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool legacyReadDword(const void* p, DWORD& value) {
    __try {
        value = *static_cast<const DWORD*>(p);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void legacySetShadow(BYTE* item, DWORD word) {
    if (!g_legacyShadowSetters) return;
    using ShadowTexFn = void(__fastcall*)(void*, void*, unsigned char, int);
    using ShadowFakeFn = void(__fastcall*)(void*, void*, int);
    __try {
        reinterpret_cast<ShadowTexFn>(rebase(g_legacy->setShadowTex.address))(item, nullptr, static_cast<unsigned char>(word & 0xff), (word >> 23) & 1);
        reinterpret_cast<ShadowFakeFn>(rebase(g_legacy->setShadowFake.address))(item, nullptr, (word >> 27) & 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// Hide car (photo mode): the cars' trees hidden by us and the items whose shadow we took (with the
// game's word). Applied every frame while hiding (the game shows a car again on its own, e.g. at a
// respawn); given back only to the cars still in the race (a car that left was freed with its player),
// forgotten with the map. It writes into the game's memory, so only in a solo race or a replay, never
// in a network race (1.6; ESWC 1.5 did it there too).
std::unordered_set<uintptr_t> g_legacyHiddenTrees;
std::unordered_map<uintptr_t, DWORD> g_legacyShadowWords;

void legacyHideCars(const LegacyState& s, bool hide) {
    if (!hide && g_legacyHiddenTrees.empty() && g_legacyShadowWords.empty()) return;
    static int s_lines = 0;
    if (hide && s.race && !kLegacyRaces[s.raceKind].solo) {
        static const void* s_refused = nullptr;
        if (s_refused != s.race && s_lines < 20) {
            s_refused = s.race;
            s_lines++;
            TMVS_LOG("engine (%s): hide car: not in a network race (%s): the cars stay", g_legacy->tag, kLegacyRaces[s.raceKind].c.name);
        }
        hide = false; // what was hidden before (a solo race) is given back
        if (g_legacyHiddenTrees.empty() && g_legacyShadowWords.empty()) return;
    }
    const LegacyEngine& e = *g_legacy;
    void* cars[72];
    const int n = legacyCarsSafe(s, cars, 72);
    int hidden = 0, back = 0;
    for (int i = 0; i < n; i++) {
        BYTE* item = nullptr;
        DWORD* flags = legacyTreeFlags(cars[i], &item);
        if (!flags) continue;
        const uintptr_t tree = reinterpret_cast<uintptr_t>(flags);
        if (hide) {
            DWORD f = 0;
            if (!legacyReadDword(flags, f)) continue;
            if ((f & kLegacyTreeVisible) && legacySetBit(flags, false)) {
                if (g_legacyHiddenTrees.insert(tree).second) hidden++;
            }
            DWORD word = 0;
            if (legacyReadDword(item + e.itemShadowWord, word) && ((word & 0xff) || ((word >> 23) & 1) || ((word >> 27) & 1))) {
                g_legacyShadowWords.emplace(reinterpret_cast<uintptr_t>(item), word); // the first word seen is the game's
                legacySetShadow(item, word & ~0x88000ffu);
            }
        } else {
            if (g_legacyHiddenTrees.count(tree) && legacySetBit(flags, true)) back++;
            auto kept = g_legacyShadowWords.find(reinterpret_cast<uintptr_t>(item));
            if (kept != g_legacyShadowWords.end()) legacySetShadow(item, kept->second);
        }
    }
    if (hide && hidden > 0 && s_lines < 20) {
        s_lines++;
        TMVS_LOG("engine (%s): hide car: %d car(s) hidden (their tree's visible bit; %u shadow(s) off)", e.tag, hidden,
                 static_cast<unsigned>(g_legacyShadowWords.size()));
    }
    if (!hide) {
        if (s_lines < 20) {
            s_lines++;
            TMVS_LOG("engine (%s): hide car: %d of %u car(s) shown again", e.tag, back, static_cast<unsigned>(g_legacyHiddenTrees.size()));
        }
        g_legacyHiddenTrees.clear();
        g_legacyShadowWords.clear();
    }
}

const char* legacyClassName(DWORD id) {
    for (const LegacyRaceClass& r : kLegacyRaces) {
        if (r.c.id == id) return r.c.name;
    }
    return id == kLegacyReplayEditor.id ? kLegacyReplayEditor.name : "another class";
}

// Once a frame (legacyFrameBeginDetour): what the game runs now, the race's events, Hide car.
void legacyPoll() {
    const LegacyEngine& e = *g_legacy;
    LegacyState s;
    if (!legacyRead(s)) {
        static int s_failed = 0;
        if (s_failed++ < 3) TMVS_LOG("engine (%s): the game's objects were not readable this frame (left alone)", e.tag);
    }
    s.puzzleRace = s.editor == kLegacyEditorPuzzle && s.race;
    const LegacyState& last = g_legacyState;
    if (s.race && s.race == last.race) {
        if (s.clock != last.clock) g_legacyClockTick = tickStamp();
        // ESWC counts the local player's starts and respawns on the race; Sunrise and Original don't:
        // there a start is the local info's run starting (its state to running, or a new start time
        // while running), a respawn its own respawn counter moving.
        bool started = e.raceStarts && s.starts != last.starts;
        if (!e.raceStarts && s.info && s.info == last.info && s.infoState == kLegacyStateRunning &&
            (last.infoState != kLegacyStateRunning || s.infoStart != last.infoStart))
            started = true;
        if (started) InterlockedIncrement(&g_raceResets);
        bool respawned = e.raceRespawns && s.respawns != last.respawns;
        if (!e.raceRespawns && e.infoRespawns && s.info && s.info == last.info && s.infoRespawns != last.infoRespawns && s.infoRespawns != 0)
            respawned = true;
        if (respawned) InterlockedIncrement(&g_respawns);
    } else if (s.race != last.race) {
        g_legacyClockTick = 0; // another race: its clock has to move first
    }
    // The log: each change of what runs (up to 60 lines).
    static int s_lines = 0;
    if (s_lines < 60) {
        if (s.raceKind != last.raceKind || s.otherRace != last.otherRace) {
            s_lines++;
            if (s.raceKind >= 0) TMVS_LOG("engine (%s): race %s (%p)", e.tag, kLegacyRaces[s.raceKind].c.name, s.race);
            else if (s.otherRace) TMVS_LOG("engine (%s): a race object of unknown class (id %08lx): no car, no race times", e.tag, s.otherRace);
            else TMVS_LOG("engine (%s): no race", e.tag);
        }
        if ((s.car != nullptr) != (last.car != nullptr) || (s.info != nullptr) != (last.info != nullptr)) {
            s_lines++;
            TMVS_LOG("engine (%s): local player %s, car %s", e.tag, s.info ? "found" : "not found",
                     s.car ? "found (position, axes and speed from the engine)" : "not found");
        }
        if (s.editor != last.editor || s.puzzleRace != last.puzzleRace) {
            s_lines++;
            if (!s.editor) TMVS_LOG("engine (%s): editor closed", e.tag);
            else if (s.replayEditor) TMVS_LOG("engine (%s): editor CConstructionEditorReplay (replay: cinematic)", e.tag);
            else if (s.puzzleRace) TMVS_LOG("engine (%s): CTrackManiaEditorPuzzle under a race: counted as the race", e.tag);
            else TMVS_LOG("engine (%s): map editor (class %08lx, not cinematic)", e.tag, static_cast<unsigned long>(s.editor));
        }
        if (s.clipViewer != last.clipViewer) {
            s_lines++;
            TMVS_LOG("engine (%s): %s", e.tag, s.clipViewer ? "a replay plays (the app's clip viewer: cinematic)" : "the replay's clip viewer is gone");
        }
        if (s.replayPlays != last.replayPlays) {
            s_lines++;
            TMVS_LOG("engine (%s): %s", e.tag, s.replayPlays ? "a ghost of the open replay replays: a replay is watched (cinematic)" : "no ghost of the open replay replays any more");
        }
        const bool underRace = s.race && s.replayMobil, wasUnderRace = last.race && last.replayMobil;
        if (underRace != wasUnderRace) {
            s_lines++;
            TMVS_LOG("engine (%s): %s", e.tag, underRace ? "a ghost of the open replay replays under a race (a replay with inputs, or a run against it)"
                                                         : "no ghost of the open replay replays under a race any more");
        }
    }
    legacyHideCars(s, g_hideCars);
    // The census's map read in an editor: once it has been the map or replay editor for 1.5 s (a race may
    // appear a moment after the puzzle editor that comes with it).
    if (g_legacyCensus) {
        static DWORD s_editorSince = 0;
        static bool s_editorLogged = false;
        if (s.editor && !s.puzzleRace) {
            const DWORD now = GetTickCount();
            if (!s_editorSince || s.editor != last.editor) {
                s_editorSince = now | 1;
                s_editorLogged = false;
            }
            if (!s_editorLogged && now - s_editorSince >= 1500) {
                s_editorLogged = true;
                legacyCensusMap(s.challenge, s.replayEditor ? "replay editor opened" : "map editor opened");
            }
        } else {
            s_editorSince = 0;
            s_editorLogged = false;
        }
    }
    g_legacyState = s;
}

// The map's identifier for the split times: the game's tag and a hash of its name (these maps carry
// no UID the misc tools could use; the name is what its file and menus show).
void legacyMapUid(const void* challenge) {
    g_legacyMapUid[0] = '\0';
    if (!challenge) return;
    uint32_t hash = 2166136261u;
    uint32_t size = 0;
    __try {
        const FastStringInt* name = reinterpret_cast<const FastStringInt*>(static_cast<const BYTE*>(challenge) + g_legacy->challengeName);
        size = name->size;
        if (!name->text || size == 0 || size > 256) return;
        for (uint32_t i = 0; i < size; i++) {
            hash = (hash ^ static_cast<uint16_t>(name->text[i])) * 16777619u;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    snprintf(g_legacyMapUid, sizeof(g_legacyMapUid), "%s-%08x", g_legacy->tag, hash);
}

using LegacySetChallengeFn = void(__fastcall*)(void*, void*, void*);
LegacySetChallengeFn g_legacySetChallenge = nullptr;

void* legacyCurrentChallenge(void* game) {
    __try {
        return legacyAt<void*>(game, g_legacy->gameChallenge);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// Every map the game runs passes here: a load (the scene is made right after), or the menu (null).
void __fastcall legacySetChallengeDetour(void* game, void* edx, void* challenge) {
    void* before = legacyCurrentChallenge(game);
    g_legacySetChallenge(game, edx, challenge);
    g_legacyHiddenTrees.clear(); // the cars go with the map: nothing given back to them
    g_legacyShadowWords.clear();
    if (challenge) {
        legacyMapUid(challenge);
        InterlockedIncrement(&g_raceResets); // a new map
        InterlockedIncrement(&g_mapLoads);
        TMVS_LOG("engine (%s): map loaded (%s)%s", g_legacy->tag, g_legacyMapUid[0] ? g_legacyMapUid : "no name", challenge == before ? ", the same map again" : "");
        if (g_legacyCensus) legacyCensusMap(challenge, "map loaded");
    } else if (before) {
        g_legacyMapUid[0] = '\0';
        InterlockedIncrement(&g_mapCloses);
        TMVS_LOG("engine (%s): map closed", g_legacy->tag);
        legacyCensusSummary();
    }
}

bool legacyCodeMatches(const LegacyCode& code) {
    if (!code.address || !code.size) return false;
    const BYTE* p = reinterpret_cast<const BYTE*>(rebase(code.address));
    return readable(p, code.size) && memcmp(p, code.bytes, code.size) == 0;
}

// Which exe runs: one of the older games (by its file name, else its link timestamp and size), then
// its SHA-256. Null with g_legacyRefused when it is one of them but not the supported build.
const LegacyEngine* identifyLegacy() {
    wchar_t path[MAX_PATH] = {};
    if (!GetModuleFileNameW(nullptr, path, MAX_PATH)) return nullptr;
    const legacy::Exe* exe = legacy::byFileName(path);
    if (!exe) {
        const BYTE* image = reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
        const IMAGE_DOS_HEADER* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
        if (!readable(dos, sizeof(*dos)) || dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
        const IMAGE_NT_HEADERS32* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(image + dos->e_lfanew);
        if (!readable(nt, sizeof(*nt)) || nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;
        for (const legacy::Exe& e : legacy::kExes) {
            if (nt->FileHeader.TimeDateStamp == e.timestamp && nt->OptionalHeader.SizeOfImage == e.imageSize) exe = &e;
        }
        if (!exe) return nullptr;
    }
    g_legacyExe = exe;
    filehash::Sha256 hash;
    char hex[65] = "unreadable";
    const bool read = filehash::ofFile(path, hash);
    if (read) filehash::toHex(hash, hex);
    const bool timestampMatches = [&] {
        const BYTE* image = reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
        const IMAGE_NT_HEADERS32* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(image + reinterpret_cast<const IMAGE_DOS_HEADER*>(image)->e_lfanew);
        return nt->FileHeader.TimeDateStamp == exe->timestamp && nt->OptionalHeader.SizeOfImage == exe->imageSize;
    }();
    if ((!read || hash != filehash::fromHex(exe->sha256)) && !exe->hashRequired && timestampMatches) {
        // ESWC as in 1.5: its timestamp and size, then every viewport slot (installLegacy) decide; a
        // file patched elsewhere (an online fix) still runs when its engine is where expected.
        TMVS_LOG("engine: %s with another SHA-256 (%s) than the 1.80 exe, but its link timestamp and size: accepted if its engine is where expected",
                 exe->name, hex);
    } else if (!read || hash != filehash::fromHex(exe->sha256)) {
        g_legacyRefused = true;
        snprintf(g_legacyRefusal, sizeof(g_legacyRefusal), "%s, but not the supported exe (SHA-256 %s, supported %.8s...): TM Vibrant Shaders stays off in this game",
                 exe->name, hex, exe->sha256);
        return nullptr;
    }
    for (const LegacyEngine* e : kLegacyEngines) {
        if (e->game == exe->game) return e;
    }
    g_legacyRefused = true;
    snprintf(g_legacyRefusal, sizeof(g_legacyRefusal), "%s: no engine table in this build of the mod: TM Vibrant Shaders stays off in this game", exe->name);
    return nullptr;
}

// --- The draw census (dev.ini [dev] LegacyCensus=1) ----------------------------------------------
// One run's survey for the materials and light work: each distinct shader the scene draws with, once
// per map (its class, its file, the first tree it drew and the textures of a CPlugShaderApply), the
// classes ShadeVisualForCurrentPass hands over, and what the map object offers (its blocks, their block
// infos and the words where the coordinates should be). Off by default: then neither hook is installed.
// Only reads; the game's draw runs unchanged.
using LegacyDrawFn = int(__fastcall*)(void*, void*, void*, void*, void*, void*);
using LegacyShadeFn = int(__fastcall*)(void*, void*, void*);
LegacyDrawFn g_legacyDraw = nullptr;
LegacyShadeFn g_legacyShade = nullptr;
constexpr DWORD kLegacyFidFile = 0x0b00a000, kLegacyFidsFolder = 0x0b00b000, kLegacyBlock = 0x24007000;
constexpr DWORD kLegacyShaderApply = 0x09026000;
constexpr size_t kLegacyNodFid = 0x08, kLegacyFidName = 0x58, kLegacyFidParent = 0x18;
// CPlugShaderApply::BitmapApply (reflection +0xac) is a nod buffer object: +0xac its own first word, +0xb0
// the count, +0xb4 the CPlugBitmapApply* list (the class's archive handler reads the count into +0xb0 and
// allocates count*4 bytes into +0xb4: ESWC 0x004fa60a, Sunrise 0x004c292a, Original 0x004c290a).
constexpr size_t kLegacyApplyTextureCount = 0xb0, kLegacyApplyTextureList = 0xb4;
constexpr size_t kLegacySamplerBitmap = 0x1c, kLegacyChallengeBlocks = 0x74;
constexpr unsigned kLegacyCensusLines = 600; // shader lines per map at most
std::unordered_set<const void*> g_censusSeen;
std::vector<std::pair<DWORD, unsigned>> g_censusDraws, g_censusShades; // class id, draws (this map)
unsigned g_censusLines = 0;
// ShadeVisualForCurrentPass calls (this map) whose +0x10 was not their tree's shader, and of those the ones
// whose material was then told by the tree's (legacyShadeDetour).
unsigned g_censusSwaps = 0, g_censusSwapsByTree = 0;

void censusCount(std::vector<std::pair<DWORD, unsigned>>& counts, DWORD id) {
    for (auto& c : counts) {
        if (c.first == id) {
            c.second++;
            return;
        }
    }
    if (counts.size() < 32) counts.emplace_back(id, 1u);
}

const char* censusClassName(DWORD id) {
    switch (id) {
    case 0x09002000: return "CPlugShader";
    case 0x09004000: return "CPlugShaderGeneric";
    case 0x09026000: return "CPlugShaderApply";
    case 0x09046000: return "CPlugShaderOld";
    case 0x09067000: return "CPlugShaderPass";
    case 0x0904f000: return "CPlugTree";
    case 0x09011000: return "CPlugBitmap";
    case 0x24005000: return "CConstructionBlockInfo";
    default: return nullptr;
    }
}

// A CFastStringInt (+0 length, +4 the text). Inside __try.
bool legacyFastString(const BYTE* at, wchar_t* out, size_t size) {
    const DWORD n = legacyAt<DWORD>(at, 0);
    const wchar_t* text = legacyAt<const wchar_t*>(at, 4);
    if (!text || n == 0 || n >= size) return false;
    memcpy(out, text, n * sizeof(wchar_t));
    out[n] = L'\0';
    return true;
}

// "Folder\Sub\File" of a nod loaded from a file: its CSystemFidFile (nod+8, as GetFidFile reads it), the
// short FileName and up to three parent folders (each told by its class id). Inside __try.
bool legacyNodPath(const void* nod, wchar_t* out, size_t size) {
    out[0] = L'\0';
    if (!nod) return false;
    const BYTE* fid = legacyAt<const BYTE*>(nod, kLegacyNodFid);
    if (!fid || legacyClassId(fid) != kLegacyFidFile) return false;
    wchar_t parts[4][128];
    if (!legacyFastString(fid + kLegacyFidName, parts[0], 128)) return false;
    int count = 1;
    const BYTE* folder = legacyAt<const BYTE*>(fid, kLegacyFidParent);
    while (count < 4 && folder && legacyClassId(folder) == kLegacyFidsFolder && legacyFastString(folder + g_legacy->folderName, parts[count], 128)) {
        count++;
        folder = legacyAt<const BYTE*>(folder, kLegacyFidParent);
    }
    for (int i = count - 1; i >= 0; i--) {
        wcsncat_s(out, size, parts[i], _TRUNCATE);
        if (i > 0) wcsncat_s(out, size, L"\\", _TRUNCATE);
    }
    return true;
}

struct LegacyCensusEntry {
    DWORD shaderClass = 0, treeClass = 0;
    bool fromTree = false; // the draw had no shader: the tree's
    wchar_t shader[260], tree[260];
    int textures = -1;     // a CPlugShaderApply's count, -1 another class, -2 its list unreadable
    DWORD badCount = 0;    // textures == -2: what was read
    const void* badList = nullptr;
    static constexpr int kTextures = 16;
    wchar_t texture[kTextures][128];
};

// The shader this draw uses (the argument, else its tree's) and its class; false when unreadable.
bool legacyDrawShader(const void* shader, const void* tree, const void*& used, DWORD& id, bool& fromTree) {
    __try {
        fromTree = !shader && tree;
        used = shader ? shader : (tree ? legacyAt<const void*>(tree, g_legacy->treeShader) : nullptr);
        id = used ? legacyClassId(used) : 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool legacyCensusRead(const void* shader, const void* tree, LegacyCensusEntry& out) {
    __try {
        out.shader[0] = out.tree[0] = L'\0';
        out.shaderClass = legacyClassId(shader);
        out.treeClass = legacyClassId(tree);
        // No name: the nod has no file (made in memory, e.g. a material's own copy of a shader), or its
        // file has no name readable here.
        if (!legacyNodPath(shader, out.shader, 260))
            wcscpy_s(out.shader, 260, legacyAt<const void*>(shader, kLegacyNodFid) ? L"(file without a name)" : L"(no file)");
        legacyNodPath(tree, out.tree, 260);
        if (out.shaderClass == kLegacyShaderApply) {
            const DWORD count = legacyAt<DWORD>(shader, kLegacyApplyTextureCount);
            const BYTE* const* list = legacyAt<const BYTE* const*>(shader, kLegacyApplyTextureList);
            if (count > 32 || (count > 0 && !readable(list, count * sizeof(void*)))) {
                out.textures = -2;
                out.badCount = count;
                out.badList = list;
                return true;
            }
            out.textures = static_cast<int>(count);
            for (int i = 0; i < out.textures && i < LegacyCensusEntry::kTextures; i++) {
                out.texture[i][0] = L'\0';
                const BYTE* bitmap = list[i] ? legacyAt<const BYTE*>(list[i], kLegacySamplerBitmap) : nullptr;
                if (!legacyNodPath(bitmap, out.texture[i], 128))
                    swprintf(out.texture[i], 128, L"(no file, class %08lx)", static_cast<unsigned long>(legacyClassId(bitmap)));
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The table's answer for a shader whose textures were read (legacymaterials.cpp; textures without a file,
// render targets and lightmaps, tell nothing).
legacymaterials::Match legacyClassifyEntry(const LegacyCensusEntry& c) {
    std::vector<std::string> keys;
    for (int i = 0; i < c.textures && i < LegacyCensusEntry::kTextures; i++) {
        if (c.texture[i][0] != L'(') keys.push_back(legacymaterials::textureKey(c.texture[i]));
    }
    return legacymaterials::classify(static_cast<int>(g_legacy->game), keys);
}

void legacyCensusDraw(const void* used, DWORD id, const void* tree, bool fromTree, bool delayed, bool count = true) {
    if (count) censusCount(delayed ? g_censusShades : g_censusDraws, id);
    if (!used || g_censusLines >= kLegacyCensusLines || !g_censusSeen.insert(used).second) return;
    LegacyCensusEntry c;
    if (!legacyCensusRead(used, tree, c)) return;
    char name[16];
    const char* known = censusClassName(c.shaderClass);
    if (!known) {
        snprintf(name, sizeof(name), "%08lx", static_cast<unsigned long>(c.shaderClass));
        known = name;
    }
    std::wstring textures;
    for (int i = 0; i < c.textures && i < LegacyCensusEntry::kTextures; i++) textures += (i ? L", " : L"") + std::wstring(c.texture[i]);
    if (c.textures > LegacyCensusEntry::kTextures) textures += L", ...";
    g_censusLines++;
    if (c.textures == -2) {
        static bool s_logged = false;
        if (!s_logged)
            TMVS_LOG("census: texture list unreadable (shader %p: count %lu, list %p); further shaders log without textures", used,
                     static_cast<unsigned long>(c.badCount), c.badList);
        s_logged = true;
        c.textures = -1;
    }
    // What LegacyMaterials makes of it (the table's material, or its class from the textures alone).
    const legacymaterials::Match m = c.textures > 0 ? legacyClassifyEntry(c) : legacymaterials::Match{};
    char verdict[160];
    snprintf(verdict, sizeof(verdict), " -> %s%s%s%s%s", legacymaterials::className(m.cls), m.material ? " (" : "", m.material ? m.material : "",
             m.material ? ")" : "", m.uncertain ? ", uncertain" : "");
    const char* how = fromTree ? " (the tree's)" : (delayed ? " (delayed)" : "");
    if (c.textures >= 0)
        TMVS_LOG("census: shader %p %s%s \"%ls\" tree \"%ls\" textures %d: %ls%s", used, known, how, c.shader, c.tree, c.textures, textures.c_str(), verdict);
    else
        TMVS_LOG("census: shader %p %s%s \"%ls\" tree \"%ls\"", used, known, how, c.shader, c.tree);
    if (g_censusLines == kLegacyCensusLines) TMVS_LOG("census: %u shaders on this map, no more are logged", kLegacyCensusLines);
}

// The shader a ShadeVisualForCurrentPass draws with (the delayed visual's +0x10), its tree (+0x04) and the
// shader that tree holds (CPlugTree's Shader); null what is unreadable.
//
// Read from the code of all three games (static, 2026-11-13): CVisionViewportDx9::RenderVisual fills the
// delayed visual with +0x10 = the very shader it hands UpdateAndRender for that tree (the tree's own, or
// the viewport's replacement for it), +0x04 = the tree, +0x08 the keeper, +0x00 the corpus (ESWC
// 0x007e5693 / UpdateAndRender 0x007e5513, Sunrise 0x006d06bd / 0x006d054a, Original 0x006cfa0d /
// 0x006cf89a). So the delayed path draws the same per-material copy with its textures (+0xb0/+0xb4) as
// the direct one; the sorted pass even reads its first texture from there (Sunrise 0x006ef6d5). Three of
// the callers put a pass shader of the engine's into +0x10 for their call and the material's back after it
// (Sunrise 0x006ccba8, 0x006dc7ae, 0x006ef7f3; ESWC 0x007f1a5e, Original 0x006dbb1e).
constexpr size_t kLegacyDelayedTree = 0x04, kLegacyDelayedShader = 0x10;

void legacyDelayedShaders(const void* delayed, const void*& shader, const void*& tree, const void*& treeShader) {
    shader = tree = treeShader = nullptr;
    __try {
        if (!delayed) return;
        shader = legacyAt<const void*>(delayed, kLegacyDelayedShader);
        tree = legacyAt<const void*>(delayed, kLegacyDelayedTree);
        treeShader = tree ? legacyAt<const void*>(tree, g_legacy->treeShader) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        tree = treeShader = nullptr;
    }
}

// Both draw hooks tell the plugin which material is drawn (engine::currentShader, materialOf: the stencil
// class of LegacyMaterials), as the Forever hooks do; with the census they also log it. The game's draw
// runs unchanged.
int __fastcall legacyDrawDetour(void* self, void* edx, void* shader, void* corpus, void* tree, void* keeper) {
    const void* used = shader;
    DWORD id = 0;
    bool fromTree = false;
    if (g_censusLogging) {
        if (legacyDrawShader(shader, tree, used, id, fromTree)) legacyCensusDraw(used, id, tree, fromTree, false);
    } else if (!shader && tree) {
        legacyDrawShader(shader, tree, used, id, fromTree);
    }
    const void* previous = g_currentShader;
    g_currentShader = used;
    const int result = g_legacyDraw(self, edx, shader, corpus, tree, keeper);
    g_currentShader = previous;
    return result;
}

DWORD legacyShaderClassId(const void* shader) {
    __try {
        return legacyClassId(shader);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 1; // unreadable
    }
}

int __fastcall legacyShadeDetour(void* self, void* edx, void* delayed) {
    const void* shader = nullptr;
    const void* tree = nullptr;
    const void* treeShader = nullptr;
    legacyDelayedShaders(delayed, shader, tree, treeShader);
    // A pass shader of the engine's in the material's place: the class is the tree's material's when the
    // pass shader tells none (two cache lookups, only on those calls; nothing changes without
    // LegacyMaterials, materialOf answers Other then).
    const bool swapped = shader && treeShader && treeShader != shader;
    const void* used = shader;
    if (swapped && g_legacyMaterialsWanted &&
        legacymaterials::useTreeShader(static_cast<unsigned char>(legacyMaterialOf(shader)), static_cast<unsigned char>(legacyMaterialOf(treeShader))))
        used = treeShader;
    if (g_censusLogging) {
        legacyCensusDraw(shader, shader ? legacyShaderClassId(shader) : 0, tree, false, true);
        if (swapped) {
            g_censusSwaps++;
            if (used != shader) g_censusSwapsByTree++;
            legacyCensusDraw(treeShader, 0, tree, true, true, false);
        }
    }
    const void* previous = g_currentShader;
    g_currentShader = used;
    const int result = g_legacyShade(self, edx, delayed);
    g_currentShader = previous;
    return result;
}

// --- LegacyMaterials: the stencil class of the material being drawn ------------------------------------
// Once per shader and map: its textures' file names are read and looked up in the table
// (legacymaterials.cpp); every later draw with it is a hash lookup of the pointer plus its stamp (its file
// node +0x08 and its texture list +0xb4, two plain reads, nothing followed: a draw with another class of
// shader, whose +0xb4 is something else, costs no exception). Each material the table names is logged once.
bool legacyShaderStamp(const void* shader, legacymaterials::Stamp& stamp) {
    __try {
        stamp.fid = legacyAt<const void*>(shader, kLegacyNodFid);
        stamp.bitmap = legacyAt<const void*>(shader, kLegacyApplyTextureList);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

legacymaterials::Match legacyClassifyShader(const void* shader) {
    LegacyCensusEntry c;
    if (!legacyCensusRead(shader, nullptr, c) || c.shaderClass != kLegacyShaderApply || c.textures <= 0) return {};
    const legacymaterials::Match m = legacyClassifyEntry(c);
    static std::unordered_set<std::string> s_logged;
    static int s_unknown = 0;
    if (m.cls != legacymaterials::LegacyClass::Unknown) {
        const std::string what = m.material ? m.material : std::string("textures:") + legacymaterials::className(m.cls);
        if (s_logged.size() < 400 && s_logged.insert(what).second)
            TMVS_LOG("materials (%s): %s%s%s -> %s%s (shader %p \"%ls\", first texture \"%ls\")", g_legacy->tag, m.environment ? m.environment : "",
                     m.environment ? " " : "", m.material ? m.material : "(by its textures)", legacymaterials::className(m.cls),
                     legacymaterials::reflectionsOff(m.cls) ? ", no reflections" : "", shader, c.shader, c.texture[0]);
    } else if (s_unknown < 40) {
        s_unknown++;
        TMVS_LOG("materials (%s): not in the table, as without LegacyMaterials: shader %p \"%ls\", %d textures, first \"%ls\"%s", g_legacy->tag, shader,
                 c.shader, c.textures, c.texture[0], s_unknown == 40 ? " (no more of these are logged)" : "");
    }
    return m;
}

// The cache keeps the table's class; its stencil class follows LegacyWetDirtRoads live (a switch, no lookup).
legacymaterials::LegacyClass legacyClassOf(const void* shader) {
    static legacymaterials::ShaderCache<legacymaterials::LegacyClass> cache;
    if (!shader || !g_legacyMaterialsWanted) return legacymaterials::LegacyClass::Unknown;
    legacymaterials::Stamp stamp;
    if (!legacyShaderStamp(shader, stamp)) return legacymaterials::LegacyClass::Unknown;
    const long generation = static_cast<long>(g_mapLoads) * 4096 + static_cast<long>(g_mapCloses);
    const legacymaterials::LegacyClass* known = cache.find(shader, stamp, generation);
    return known ? *known : cache.put(shader, stamp, legacyClassifyShader(shader).cls);
}

Material legacyMaterialOf(const void* shader) {
    if (!shader || !g_legacyMaterialsWanted) return Material::Other;
    return static_cast<Material>(legacymaterials::stencilClass(legacyClassOf(shader), g_legacyWetDirtRoads));
}

// The material's file and textures for F12's capture_NNN.mat (engine::materialFile, materialTextures).
bool legacyMaterialFile(const void* shader, wchar_t* out, size_t size) {
    __try {
        return legacyNodPath(shader, out, size);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool legacyMaterialTextures(const void* shader, wchar_t* out, size_t size) {
    LegacyCensusEntry c;
    out[0] = L'\0';
    if (!legacyCensusRead(shader, nullptr, c) || c.textures <= 0) return false;
    size_t used = 0;
    for (int i = 0; i < c.textures && i < LegacyCensusEntry::kTextures; i++) {
        const size_t length = wcslen(c.texture[i]);
        if (used + length + 3 >= size) break;
        if (used) {
            wcscpy_s(out + used, size - used, L"; ");
            used += 2;
        }
        wcscpy_s(out + used, size - used, c.texture[i]);
        used += length;
    }
    return used > 0;
}

// The colour map among a 2006 engine material's textures (the minimap's Real look), by its file as on
// Forever: the name ending in D (StadiumRoadD, StadiumRoadBorderD; N, S, O the others), Stadium's grass
// StadiumGrass1/2, else the texture that tells the material (legacyDiffuseRank). Its CPlugBitmap: the texture
// list's entry +0x1c (see kLegacySamplerBitmap). The Direct3D texture is read by materialDiffuse with
// Forever's offsets: the state block hands the bitmap's +0x14 (its texture keeper, made on demand) +0xc to
// SetTexture (ESWC 0x007dbaf9..0x007dbb34, 0x007dc0a0..0x007dc0d5; Sunrise's keeper sets its +0xc at
// 0x006d0db3, called with the bitmap's +0x14 at 0x006db4ba and 0x006fffaf).
// Once per material and map.
struct LegacyDiffuse {
    const void* bitmap = nullptr;
    std::wstring file;
};
// How much a texture looks like the colour map: 3 a name ending in D, 2 Stadium's grass, 1 any other texture
// that tells a material (Sunrise's and Original's materials mostly have one texture, "BayBridgeRoad", without
// a suffix) and isn't a normal, specular, occlusion or light map (N, S, O, L after a small letter), 0 none.
int legacyDiffuseRank(const wchar_t* name, size_t length) {
    if (length > 1 && name[length - 1] == L'D') return 3;
    if (length > 12 && !_wcsnicmp(name, L"StadiumGrass", 12) && iswdigit(name[12])) return 2;
    if (length > 1 && wcschr(L"NSOL", name[length - 1]) && iswlower(name[length - 2])) return 0;
    const std::wstring part(name, length);
    return legacymaterials::genericTexture(legacymaterials::textureKey(part.c_str())) ? 0 : 1;
}

const void* legacyFindDiffuse(const void* shader, std::wstring& file) {
    __try {
        if (legacyClassId(shader) != kLegacyShaderApply) return nullptr;
        const DWORD count = legacyAt<DWORD>(shader, kLegacyApplyTextureCount);
        const BYTE* const* list = legacyAt<const BYTE* const*>(shader, kLegacyApplyTextureList);
        if (!list || count == 0 || count > 32 || !readable(list, count * sizeof(void*))) return nullptr;
        const void* best = nullptr;
        int bestRank = 0;
        for (DWORD i = 0; i < count; i++) {
            const BYTE* bitmap = list[i] ? legacyAt<const BYTE*>(list[i], kLegacySamplerBitmap) : nullptr;
            wchar_t name[128];
            if (!bitmap || !legacyNodPath(bitmap, name, 128)) continue;
            const wchar_t* shortName = wcsrchr(name, L'\\');
            shortName = shortName ? shortName + 1 : name;
            const wchar_t* dot = wcschr(shortName, L'.');
            const size_t length = dot ? static_cast<size_t>(dot - shortName) : wcslen(shortName);
            const int rank = legacyDiffuseRank(shortName, length);
            if (rank > bestRank) {
                bestRank = rank;
                best = bitmap;
                file.assign(shortName, length);
            }
        }
        return best;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

const void* legacyDiffuseBitmap(const void* shader, wchar_t* file, size_t size) {
    static legacymaterials::ShaderCache<LegacyDiffuse> cache;
    legacymaterials::Stamp stamp;
    if (!shader || !legacyShaderStamp(shader, stamp)) return nullptr;
    const long generation = static_cast<long>(g_mapLoads) * 4096 + static_cast<long>(g_mapCloses);
    const LegacyDiffuse* known = cache.find(shader, stamp, generation);
    if (!known) {
        LegacyDiffuse d;
        d.bitmap = legacyFindDiffuse(shader, d.file);
        known = &cache.put(shader, stamp, d);
    }
    if (file && size) wcsncpy_s(file, size, known->file.c_str(), _TRUNCATE);
    return known->bitmap;
}

std::string censusCounts(const std::vector<std::pair<DWORD, unsigned>>& counts) {
    std::string out;
    for (const auto& c : counts) {
        char item[64];
        const char* name = censusClassName(c.first);
        if (name) snprintf(item, sizeof(item), "%s%s %u", out.empty() ? "" : ", ", name, c.second);
        else snprintf(item, sizeof(item), "%s%08lx %u", out.empty() ? "" : ", ", static_cast<unsigned long>(c.first), c.second);
        out += item;
    }
    return out.empty() ? "none" : out;
}

// The map's end (or the census's next map): what the draws used, then everything starts over.
void legacyCensusSummary() {
    if (!g_censusLogging) return;
    if (!g_censusDraws.empty() || !g_censusShades.empty())
        TMVS_LOG("census: draws by shader class: %s; ShadeVisualForCurrentPass by the class at delayed+0x10: %s; %u distinct shaders; "
                 "%u ShadeVisualForCurrentPass calls with another shader than their tree's (%u of them classed by the tree's)",
                 censusCounts(g_censusDraws).c_str(), censusCounts(g_censusShades).c_str(), static_cast<unsigned>(g_censusSeen.size()), g_censusSwaps,
                 g_censusSwapsByTree);
    g_censusSwaps = g_censusSwapsByTree = 0;
    g_censusSeen.clear();
    g_censusDraws.clear();
    g_censusShades.clear();
    g_censusLines = 0;
}

struct LegacyCensusBlock {
    DWORD blockClass = 0, infoClass = 0;
    DWORD words[5] = {}; // +0x38 .. +0x48: the coordinates (x, y, z) and the direction are expected here
    wchar_t info[260];
};

bool legacyCensusMapRead(const void* challenge, DWORD& count, DWORD& valid, wchar_t* decoration, LegacyCensusBlock* blocks, int max, int& read) {
    __try {
        read = 0;
        decoration[0] = L'\0';
        legacyNodPath(legacyAt<const void*>(challenge, g_legacy->challengeDecoration), decoration, 260);
        count = legacyAt<DWORD>(challenge, kLegacyChallengeBlocks);
        const BYTE* const* list = legacyAt<const BYTE* const*>(challenge, kLegacyChallengeBlocks + 4);
        valid = 0;
        if (count > 100000 || !list) return true;
        for (DWORD i = 0; i < count; i++) {
            const BYTE* block = list[i];
            if (legacyClassId(block) != kLegacyBlock) continue;
            valid++;
            if (read >= max) continue;
            LegacyCensusBlock& b = blocks[read++];
            b.blockClass = kLegacyBlock;
            const void* info = legacyAt<const void*>(block, 0x24);
            b.infoClass = legacyClassId(info);
            for (int w = 0; w < 5; w++) b.words[w] = legacyAt<DWORD>(block, 0x38 + 4 * w);
            b.info[0] = L'\0';
            legacyNodPath(info, b.info, 260);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// What the map object offers (census run 3: the minimap's block list, the map's own data).
void legacyCensusMap(const void* challenge, const char* why) {
    legacyCensusSummary();
    if (!challenge) {
        TMVS_LOG("census: %s: no map object", why);
        return;
    }
    static LegacyCensusBlock s_blocks[12];
    DWORD count = 0, valid = 0;
    int read = 0;
    wchar_t decoration[260];
    if (!legacyCensusMapRead(challenge, count, valid, decoration, s_blocks, 12, read)) {
        TMVS_LOG("census: %s: the map object was not readable", why);
        return;
    }
    TMVS_LOG("census: %s: map %p, decoration \"%ls\", Blocks (+0x74) %lu, of them CConstructionBlock %lu; no Comments member in this "
             "engine's map class",
             why, challenge, decoration, static_cast<unsigned long>(count), static_cast<unsigned long>(valid));
    for (int i = 0; i < read; i++) {
        const LegacyCensusBlock& b = s_blocks[i];
        TMVS_LOG("census:   block %d: info %s \"%ls\", +0x38.. %lu %lu %lu, +0x44 %lu, +0x48 %08lx", i,
                 censusClassName(b.infoClass) ? censusClassName(b.infoClass) : "(other class)", b.info, static_cast<unsigned long>(b.words[0]),
                 static_cast<unsigned long>(b.words[1]), static_cast<unsigned long>(b.words[2]), static_cast<unsigned long>(b.words[3]),
                 static_cast<unsigned long>(b.words[4]));
    }
}

// --- Census: the scene's lamps (read only, once per map) -------------------------------------------------
// The 2006 engine lights a visual with up to two point lights of its own: ShadeVisualForCurrentPass takes
// the zone the viewport draws (LegacyEngine::currentViewport, viewportZone), the zone's elements of kind 3
// (CHmsZone +0x64: +0x04 a table of {first, count} per kind, +0x10 the elements; 0x006f3bc0(3, 1) in
// Sunrise), keeps those whose GxLight is on, and enables the two nearest for the draw (D3D LightEnable, and
// their colour, range and position for the shader: Sunrise 0x006ecee1..0x006ed2a3). Each element is a
// CHmsCorpusLight (Location +0x18: the rotation, then the position at +0x3c; Light +0x48, a CHmsLight:
// BitmapFlare +0x78, BitmapSprite +0x7c, BitmapProjector +0x80, ItemContainer +0x98, MainGxLight +0xa0;
// reflection, the same in the three games). The GxLight has no reflection; read from that code: +0x20
// bit 0 on, +0x30 its intensity (compared with a minimum), +0x34 its colour, +0x64 its range (the distance
// is divided by it). The census logs them once per map: which lamps the game has, which belong to the car.
constexpr size_t kZoneElements = 0x64, kElementsKinds = 0x04, kElementsList = 0x10, kKindCorpusLights = 3;
constexpr size_t kCorpusLightLocation = 0x18, kCorpusLightLight = 0x48;
constexpr size_t kHmsLightFlare = 0x78, kHmsLightSprite = 0x7c, kHmsLightProjector = 0x80, kHmsLightItem = 0x98, kHmsLightGx = 0xa0;
constexpr size_t kGxLightFlags = 0x20, kGxLightIntensity = 0x30, kGxLightColor = 0x34, kGxLightRange = 0x64;
constexpr DWORD kLegacyCorpusLight = 0x0600f000, kLegacyHmsLight = 0x0600c000;
constexpr int kCensusLights = 48; // lamps logged per map at most

struct LegacyCensusLight {
    const void* corpus = nullptr;
    DWORD corpusClass = 0, lightClass = 0, flags = 0;
    uintptr_t gxTable = 0;
    float intensity = 0.0f, color[3] = {}, range = 0.0f, position[3] = {}, axisZ[3] = {};
    const void* item = nullptr;
    bool projector = false, flare = false, sprite = false;
};

// The zone and its lamps (count: all of them, out: the first `max`); false when something was unreadable.
bool legacyCensusLightsRead(const void*& zone, DWORD& count, LegacyCensusLight* out, int max, int& read) {
    zone = nullptr;
    count = 0;
    read = 0;
    __try {
        const BYTE* viewport = *reinterpret_cast<const BYTE* const*>(rebase(g_legacy->currentViewport));
        zone = viewport ? legacyAt<const void*>(viewport, g_legacy->viewportZone) : nullptr;
        if (!zone) return true;
        const BYTE* elements = static_cast<const BYTE*>(zone) + kZoneElements;
        const BYTE* kinds = legacyAt<const BYTE*>(elements, kElementsKinds);
        const BYTE* const* list = legacyAt<const BYTE* const*>(elements, kElementsList);
        if (!kinds || !list) return true;
        const DWORD first = legacyAt<DWORD>(kinds, kKindCorpusLights * 8);
        count = legacyAt<DWORD>(kinds, kKindCorpusLights * 8 + 4);
        if (count > 65536 || first > 1000000) return false;
        for (DWORD i = 0; i < count && read < max; i++) {
            const BYTE* corpus = list[first + i];
            if (!corpus) continue;
            LegacyCensusLight& l = out[read++];
            l = LegacyCensusLight();
            l.corpus = corpus;
            l.corpusClass = legacyClassId(corpus);
            const float* iso = reinterpret_cast<const float*>(corpus + kCorpusLightLocation);
            for (int k = 0; k < 3; k++) {
                l.position[k] = iso[9 + k];
                l.axisZ[k] = iso[k * 3 + 2];
            }
            const BYTE* light = legacyAt<const BYTE*>(corpus, kCorpusLightLight);
            if (!light) continue;
            l.lightClass = legacyClassId(light);
            l.item = legacyAt<const void*>(light, kHmsLightItem);
            l.projector = legacyAt<const void*>(light, kHmsLightProjector) != nullptr;
            l.flare = legacyAt<const void*>(light, kHmsLightFlare) != nullptr;
            l.sprite = legacyAt<const void*>(light, kHmsLightSprite) != nullptr;
            const BYTE* gx = legacyAt<const BYTE*>(light, kHmsLightGx);
            if (!gx) continue;
            l.gxTable = legacyAt<uintptr_t>(gx, 0);
            l.flags = legacyAt<DWORD>(gx, kGxLightFlags);
            l.intensity = legacyAt<float>(gx, kGxLightIntensity);
            for (int k = 0; k < 3; k++) l.color[k] = legacyAt<float>(gx, kGxLightColor + 4 * k);
            l.range = legacyAt<float>(gx, kGxLightRange);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The car's item (its lamps hang on it), null without a car.
const void* legacyCensusCarItem() {
    const void* car = legacyRunningCar();
    __try {
        return car ? legacyAt<const void*>(car, g_legacy->mobilItem) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// Once per map: when its car has run for two seconds (its lamps are in the zone then), or after twenty
// seconds without one (the editor, a replay, the menu scene). A frame without a zone tries the next one.
void legacyCensusLightsTick() {
    static long s_generation = -1;
    static unsigned s_frames = 0, s_carFrames = 0;
    static bool s_done = false;
    const long generation = static_cast<long>(g_mapLoads) * 4096 + static_cast<long>(g_mapCloses);
    if (generation != s_generation) {
        s_generation = generation;
        s_frames = s_carFrames = 0;
        s_done = false;
    }
    if (s_done) return;
    s_frames++;
    const void* carItem = legacyCensusCarItem();
    if (carItem) s_carFrames++;
    if (s_carFrames < 120 && s_frames < 1200) return;
    static LegacyCensusLight s_lights[kCensusLights];
    const void* zone = nullptr;
    DWORD count = 0;
    int read = 0;
    if (!legacyCensusLightsRead(zone, count, s_lights, kCensusLights, read)) {
        s_done = true;
        TMVS_LOG("census: lights: the zone's lamps were not readable (zone %p)", zone);
        return;
    }
    if (!zone) {
        if (s_frames >= 2400) {
            s_done = true;
            TMVS_LOG("census: lights: no zone in the viewport (%s +0x%x)", g_legacy->tag, static_cast<unsigned>(g_legacy->viewportZone));
        }
        return;
    }
    s_done = true;
    int on = 0, ofCar = 0, projectors = 0;
    for (int i = 0; i < read; i++) {
        on += s_lights[i].flags & 1 ? 1 : 0;
        ofCar += carItem && s_lights[i].item == carItem ? 1 : 0;
        projectors += s_lights[i].projector ? 1 : 0;
    }
    TMVS_LOG("census: lights: zone %p holds %lu lamps (CHmsCorpusLight); of the first %d: %d on, %d with a projector, %d on the car (item %p)%s", zone,
             static_cast<unsigned long>(count), read, on, projectors, ofCar, carItem, carItem ? "" : ", no car running");
    for (int i = 0; i < read; i++) {
        const LegacyCensusLight& l = s_lights[i];
        TMVS_LOG("census:   lamp %d: %p %s/%s, gx vtable %08lx flags %08lx%s, intensity %.2f, colour %.2f %.2f %.2f, range %.1f, at %.1f %.1f %.1f, "
                 "z axis %.2f %.2f %.2f, item %p%s%s%s%s",
                 i, l.corpus, l.corpusClass == kLegacyCorpusLight ? "CHmsCorpusLight" : "(other class)", l.lightClass == kLegacyHmsLight ? "CHmsLight" : "(other)",
                 static_cast<unsigned long>(l.gxTable), static_cast<unsigned long>(l.flags), l.flags & 1 ? " (on)" : " (off)", l.intensity, l.color[0], l.color[1],
                 l.color[2], l.range, l.position[0], l.position[1], l.position[2], l.axisZ[0], l.axisZ[1], l.axisZ[2], l.item,
                 carItem && l.item == carItem ? " (the car's)" : "", l.projector ? ", projector" : "", l.flare ? ", flare" : "", l.sprite ? ", sprite" : "");
    }
}

// CDx9ShaderKeeper::UpdateAndRender and ShadeVisualForCurrentPass, once (the census, LegacyMaterials).
bool installLegacyDrawHooks(const LegacyEngine& e) {
    if (g_legacyDrawHooksTried) return g_legacyDraw || g_legacyShade;
    g_legacyDrawHooksTried = true;
    static inlinehook::Hook s_draw, s_shade;
    const char* why = nullptr;
    if (legacyCodeMatches(e.drawTree) && inlinehook::install(reinterpret_cast<void*>(rebase(e.drawTree.address)), reinterpret_cast<void*>(&legacyDrawDetour), s_draw, &why))
        g_legacyDraw = reinterpret_cast<LegacyDrawFn>(s_draw.trampoline);
    if (legacyCodeMatches(e.shadeVisual) &&
        inlinehook::install(reinterpret_cast<void*>(rebase(e.shadeVisual.address)), reinterpret_cast<void*>(&legacyShadeDetour), s_shade, &why))
        g_legacyShade = reinterpret_cast<LegacyShadeFn>(s_shade.trampoline);
    TMVS_LOG("engine (%s): draw hooks (materials%s): UpdateAndRender %s, ShadeVisualForCurrentPass %s%s%s", e.tag, g_censusLogging ? ", census" : "",
             g_legacyDraw ? "hooked" : "NOT hooked", g_legacyShade ? "hooked" : "NOT hooked", why ? ": " : "", why ? why : "");
    return g_legacyDraw || g_legacyShade;
}

void installLegacyCensus(const LegacyEngine& e) {
    if (!g_legacyCensus) return;
    g_censusLogging = true;
    installLegacyDrawHooks(e);
    TMVS_LOG("engine (%s): census on (dev.ini LegacyCensus): each shader of UpdateAndRender and ShadeVisualForCurrentPass logged once per map", e.tag);
}

// The export's file writer (see LegacyEngine::aviOpen): TMNF's six AVI detours, so videofile.cpp writes the
// MP4 as on Forever. Inline hooks with relocation (Close starts with a call). All six or none.
void installLegacyVideoFile(const LegacyEngine& e) {
    static inlinehook::Hook s_hooks[6];
    const struct {
        const LegacyCode& code;
        void* detour;
        void** original;
    } avi[] = {{e.aviOpen, reinterpret_cast<void*>(&aviOpenDetour), reinterpret_cast<void**>(&g_aviOpen)},
               {e.aviVideoOpen, reinterpret_cast<void*>(&aviVideoOpenDetour), reinterpret_cast<void**>(&g_aviVideoOpen)},
               {e.aviVideoWrite, reinterpret_cast<void*>(&aviVideoWriteDetour), reinterpret_cast<void**>(&g_aviVideoWrite)},
               {e.aviAudioOpen, reinterpret_cast<void*>(&aviAudioOpenDetour), reinterpret_cast<void**>(&g_aviAudioOpen)},
               {e.aviAudioWrite, reinterpret_cast<void*>(&aviAudioWriteDetour), reinterpret_cast<void**>(&g_aviAudioWrite)},
               {e.aviClose, reinterpret_cast<void*>(&aviDestroyDetour), reinterpret_cast<void**>(&g_aviDestroy)}};
    for (const auto& a : avi) {
        if (!legacyCodeMatches(a.code)) {
            TMVS_LOG("engine (%s): the video export's file writer does not match this executable: the game's AVI as always, no MP4", e.tag);
            return;
        }
    }
    int done = 0;
    for (size_t i = 0; i < sizeof(avi) / sizeof(avi[0]); i++) {
        const char* why = nullptr;
        if (!inlinehook::install(reinterpret_cast<void*>(rebase(avi[i].code.address)), avi[i].detour, s_hooks[i], &why)) {
            TMVS_LOG("engine (%s): the video export's file writer: hook %u failed (%s)", e.tag, static_cast<unsigned>(i), why ? why : "?");
            break;
        }
        *avi[i].original = s_hooks[i].trampoline;
        done++;
    }
    if (done != 6) {
        // Not all of them: back to the game's writer everywhere (a frame without the open would go nowhere).
        for (int i = 0; i < done; i++) {
            inlinehook::remove(s_hooks[i]);
            *avi[i].original = nullptr;
        }
        return;
    }
    g_aviAlign = 16;
    TMVS_LOG("engine (%s): the video export's file writer hooked (the MP4 export as on Forever)", e.tag);
}

// The 2006 engine: the same detour on its ZClipCompute, after its first bytes are checked (LegacyEngine::zclip).
void installLegacyZClip(const LegacyEngine& e) {
    static inlinehook::Hook s_hook;
    const char* why = nullptr;
    if (!legacyCodeMatches(e.zclip)) {
        TMVS_LOG("engine (%s): the camera's far plane (CHmsCamera::ZClipCompute) does not match this executable: ViewDistance off", e.tag);
        return;
    }
    if (!inlinehook::install(reinterpret_cast<void*>(rebase(e.zclip.address)), reinterpret_cast<void*>(&zclipDetour), s_hook, &why)) {
        TMVS_LOG("engine (%s): the camera's far plane: hook failed (%s): ViewDistance off", e.tag, why ? why : "?");
        return;
    }
    g_zclipLayout = &kLegacyZClip;
    g_zclip = reinterpret_cast<ZClipFn>(s_hook.trampoline);
    TMVS_LOG("engine (%s): the camera's far plane hooked (CHmsCamera::ZClipCompute at %p): ViewDistance on", e.tag,
             reinterpret_cast<void*>(rebase(e.zclip.address)));
}

// One of the older games (identifyLegacy): the viewport's frame and camera hooks, the view and
// projection, the keyboard read, the map loads and the race readers. False when the executable isn't
// one of them, or its viewport isn't where expected (then nothing is hooked).
// Not a 2006-engine game (Forever, United, a refused exe): the legacy dev.ini keys stay off.
void legacyDevKeysIgnored() {
    if (g_legacyCensusWanted) TMVS_LOG("dev: LegacyCensus ignored (not a 2006-engine game)");
    g_legacyCensus = false;
}

bool installLegacy() {
    const LegacyEngine* found = identifyLegacy();
    if (!found) return false;
    const LegacyEngine& e = *found;
    void** table = reinterpret_cast<void**>(rebase(e.viewportVTable));
    const struct {
        const LegacySlot& slot;
        const char* name;
    } slots[] = {{e.frameBegin, "RenderFrameBegin"}, {e.cameraBegin, "RenderCameraBegin"}, {e.cameraEnd, "RenderCameraEnd"},
                 {e.overlayZones, "RenderOverlayZones"}, {e.frameEnd, "RenderFrameEnd"}, {e.viewMatrix, "ComputeDriverViewMatrix"},
                 {e.projection, "ComputeDriverProjection"}};
    for (const auto& s : slots) {
        if (!readable(&table[s.slot.index], sizeof(void*)) || reinterpret_cast<uintptr_t>(table[s.slot.index]) != rebase(s.slot.function)) {
            g_legacyRefused = true;
            snprintf(g_legacyRefusal, sizeof(g_legacyRefusal), "%s (the supported exe) but CVisionViewportDx9::%s is not where expected: TM Vibrant Shaders stays off",
                     g_legacyExe->name, s.name);
            return false;
        }
    }
    g_legacy = &e;
    patchEntry(&table[e.frameBegin.index], reinterpret_cast<void*>(&legacyFrameBeginDetour), g_frameBegin);
    patchEntry(&table[e.cameraBegin.index], reinterpret_cast<void*>(&cameraBeginDetour), g_cameraBegin);
    patchEntry(&table[e.cameraEnd.index], reinterpret_cast<void*>(&cameraEndDetour), g_cameraEnd);
    patchEntry(&table[e.overlayZones.index], reinterpret_cast<void*>(&overlayZonesDetour), g_overlayZones);
    patchEntry(&table[e.frameEnd.index], reinterpret_cast<void*>(&frameEndDetour), g_frameEnd);
    patchEntry(&table[e.viewMatrix.index], reinterpret_cast<void*>(&viewMatrixDetour), g_viewMatrix);
    patchEntry(&table[e.projection.index], reinterpret_cast<void*>(&legacyProjectionDetour), g_legacyProjection);
    if (legacyCodeMatches(e.readInput))
        g_legacyReadInput = reinterpret_cast<ReadInputResultFn>(
            jumpToDetour(reinterpret_cast<BYTE*>(rebase(e.readInput.address)), e.readInput.size, reinterpret_cast<void*>(&legacyReadInputDetour)));
    if (!g_legacyReadInput) TMVS_LOG("engine (%s): the keyboard read not where expected: Esc in the menu also reaches the game", e.tag);
    if (legacyCodeMatches(e.setChallenge))
        g_legacySetChallenge = reinterpret_cast<LegacySetChallengeFn>(
            jumpToDetour(reinterpret_cast<BYTE*>(rebase(e.setChallenge.address)), e.setChallenge.size, reinterpret_cast<void*>(&legacySetChallengeDetour)));
    g_legacyShadowSetters = legacyCodeMatches(e.setShadowTex) && legacyCodeMatches(e.setShadowFake);
    // The dev.ini key meant for these games (see g_legacyCensusWanted): only now, the game recognised.
    g_legacyCensus = g_legacyCensusWanted;
    installLegacyVideoFile(e);
    installLegacyCensus(e);
    legacyBlockDetailFound(); // logs whether BlockDetail can work here
    legacyGrassReachFound();  // and GrassReach
    installLegacyZClip(e);
    {
        // DisableGameFX: CSceneFxColors::CanActive, after checking the slot holds it.
        void** entry = reinterpret_cast<void**>(rebase(e.colorsVTable)) + e.colorsCanActive.index;
        if (e.colorsVTable && readable(entry, sizeof(void*)) && reinterpret_cast<uintptr_t>(*entry) == rebase(e.colorsCanActive.function)) {
            patchEntry(entry, reinterpret_cast<void*>(&colorsCanActiveDetour), g_fxCanActive[1]);
            TMVS_LOG("engine (%s): the game's colour filter (CSceneFxColors::CanActive) hooked: DisableGameFX on (no bloom in this engine)", e.tag);
        } else {
            TMVS_LOG("engine (%s): the game's colour filter does not match this executable: DisableGameFX off", e.tag);
        }
    }
    {
        // Auto photo mode: the free camera's switch, after its first bytes are checked.
        static inlinehook::Hook s_freeCam;
        const char* why = nullptr;
        if (!legacyCodeMatches(e.freeCamSetActive)) {
            TMVS_LOG("engine (%s): the free camera's switch does not match this executable: no auto photo mode", e.tag);
        } else if (!inlinehook::install(reinterpret_cast<void*>(rebase(e.freeCamSetActive.address)), reinterpret_cast<void*>(&freeCamDetour), s_freeCam, &why)) {
            TMVS_LOG("engine (%s): the free camera's switch: hook failed (%s): no auto photo mode", e.tag, why ? why : "?");
        } else {
            g_freeCamSet = reinterpret_cast<FreeCamFn>(s_freeCam.trampoline);
            TMVS_LOG("engine (%s): the free camera's switch hooked (CGameControlCameraFree::SetIsActive): auto photo mode on", e.tag);
        }
    }
    TMVS_LOG("engine (%s): race and car readers on (classes told by their ids), map loads %s, car shadow setters %s%s", e.tag,
             g_legacySetChallenge ? "hooked (SetChallenge)" : "NOT hooked", g_legacyShadowSetters ? "found" : "not found",
             e.gameClipViewer ? "" : "; no clip viewer in this game (a replay is its replay editor)");
    return true;
}

// EShadow: 0 None, 1 Minimum, 2 Medium, 3 High, 4 VeryHigh, 5 Complex (assumed launcher order).
void __fastcall shadowsSetDetour(void* self, void* edx, int mode) {
    g_shadowsSet(self, edx, g_forcedShadows >= 0 ? g_forcedShadows : mode);
}

} // namespace

void forceShadows(int mode) {
    g_forcedShadows = mode;
}

bool install(const Callbacks& callbacks) {
    if (g_active) return true;

    g_callbacks = callbacks;
    if (installLegacy()) {
        g_active = true;
        if (g_legacy->game == legacy::Game::Eswc)
            TMVS_LOG("engine: TrackMania Nations ESWC (TmNationsESWC.exe 0.1.7.9, unofficial 1.80 patch), CVisionViewportDx9 hooks installed (module base %p)%s",
                     GetModuleHandleW(nullptr), g_legacyReadInput ? ", keyboard read hooked" : "");
        else
            TMVS_LOG("engine: %s (%ls, SHA-256 %.8s... as supported), CVisionViewportDx9 hooks installed (module base %p)%s", g_legacyExe->name,
                     g_legacyExe->file, g_legacyExe->sha256, GetModuleHandleW(nullptr), g_legacyReadInput ? ", keyboard read hooked" : "");
        return true;
    }
    legacyDevKeysIgnored();
    if (g_legacyRefused) {
        TMVS_LOG("engine: %s", g_legacyRefusal);
        return false;
    }

    const Slot slots[] = {kRenderFrameBegin, kRenderCameraBegin, kRenderCameraEnd, kRenderOverlayZones,
                          kRenderFrameEnd, kComputeDriverViewMatrix, kComputeDriverProjection, kRenderShadowsSet};
    for (const GameBuild& build : kBuilds) {
        bool match = true;
        for (const Slot& slot : slots) match = match && verify(build, slot);
        if (match) {
            g_build = &build;
            break;
        }
    }
    if (!g_build) {
        TMVS_LOG("engine: unknown TmForever.exe build (neither Nations nor United Forever), engine hooks disabled");
        return false;
    }

    g_callbacks = callbacks;
    patch(kRenderFrameBegin, reinterpret_cast<void*>(&frameBeginDetour), g_frameBegin);
    patch(kRenderCameraBegin, reinterpret_cast<void*>(&cameraBeginDetour), g_cameraBegin);
    patch(kRenderCameraEnd, reinterpret_cast<void*>(&cameraEndDetour), g_cameraEnd);
    patch(kRenderOverlayZones, reinterpret_cast<void*>(&overlayZonesDetour), g_overlayZones);
    patch(kRenderFrameEnd, reinterpret_cast<void*>(&frameEndDetour), g_frameEnd);
    patch(kComputeDriverViewMatrix, reinterpret_cast<void*>(&viewMatrixDetour), g_viewMatrix);
    patch(kComputeDriverProjection, reinterpret_cast<void*>(&projectionDetour), g_projection);
    patch(kRenderShadowsSet, reinterpret_cast<void*>(&shadowsSetDetour), g_shadowsSet);
    g_tracksUpdate = reinterpret_cast<TracksUpdateFn>(inlineHook(kClipTracksUpdate, reinterpret_cast<void*>(&tracksUpdateDetour)));
    g_updateCams = reinterpret_cast<UpdateCamsFn>(inlineHook(kClipViewerCams, reinterpret_cast<void*>(&updateCamsDetour)));
    g_doShoot = reinterpret_cast<DoShootFn>(inlineHook(kVideoShootSite, reinterpret_cast<void*>(&doShootDetour)));
    g_waterPlane = reinterpret_cast<WaterPlaneFn>(inlineHook(kWaterPlaneSite, reinterpret_cast<void*>(&waterPlaneDetour)));
    g_tileHeight = reinterpret_cast<TileHeightFn>(inlineHook(kWaterTileHeight, reinterpret_cast<void*>(&tileHeightDetour)));
    g_raceReset = reinterpret_cast<RaceResetFn>(inlineHook(kRaceResetSite, reinterpret_cast<void*>(&raceResetDetour)));
    g_respawn = reinterpret_cast<RespawnFn>(inlineHook(kRespawnSite, reinterpret_cast<void*>(&respawnDetour)));
    g_removeBlock = reinterpret_cast<RemoveBlockFn>(inlineHook(kRemoveBlockSite, reinterpret_cast<void*>(&removeBlockDetour)));
    g_loadDecoration = reinterpret_cast<LoadDecorationFn>(inlineHook(kLoadDecorationSite, reinterpret_cast<void*>(&loadDecorationDetour)));
    g_setChallenge = reinterpret_cast<SetChallengeFn>(inlineHook(kSetChallengeSite, reinterpret_cast<void*>(&setChallengeDetour)));
    g_freeCamSet = reinterpret_cast<FreeCamFn>(inlineHook(kFreeCamSite, reinterpret_cast<void*>(&freeCamDetour)));
    g_zclip = reinterpret_cast<ZClipFn>(inlineHook(kZClipSite, reinterpret_cast<void*>(&zclipDetour)));
    g_drawShader = reinterpret_cast<DrawShaderFn>(inlineHook(kDrawShaderSite, reinterpret_cast<void*>(&drawShaderDetour)));
    blockorder::setIdNameFunction(rebase(g_build->idGetString));
    g_drawPass = reinterpret_cast<DrawPassFn>(inlineHook(kDrawPassSite, reinterpret_cast<void*>(&drawPassDetour)));
    g_lensFlare = reinterpret_cast<LensFlareFn>(inlineHook(kLensFlareSite, reinterpret_cast<void*>(&lensFlareDetour)));
    g_readInput = reinterpret_cast<ReadInputFn>(inlineHook(kReadInputSite, reinterpret_cast<void*>(&readInputDetour)));
    g_interfaceSet = reinterpret_cast<InterfaceSetFn>(inlineHook(kInterfaceSetSite, reinterpret_cast<void*>(&interfaceSetDetour)));
    g_mediaInterface = reinterpret_cast<MediaInterfaceFn>(inlineHook(kMediaInterfaceSite, reinterpret_cast<void*>(&mediaInterfaceDetour)));
    if (g_mediaInterface) {
        TMVS_LOG("engine: the replay editor's interface hook installed (Hide editor)");
    } else {
        const BYTE* code = reinterpret_cast<const BYTE*>(rebase(g_build->sites[kMediaInterface]));
        BYTE bytes[8] = {};
        if (readable(code, 8)) memcpy(bytes, code, 8);
        TMVS_LOG("engine: the replay editor's interface hook does not match this executable (bytes %02x %02x %02x %02x %02x %02x %02x %02x): Hide editor off",
                 bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5], bytes[6], bytes[7]);
    }
    g_loadScene = reinterpret_cast<LoadSceneFn>(inlineHook(kLoadSceneSite, reinterpret_cast<void*>(&loadSceneDetour)));
    g_clipTriggers = reinterpret_cast<ClipTriggersFn>(inlineHook(kClipTriggersSite, reinterpret_cast<void*>(&clipTriggersDetour)));
    g_jumpTime = reinterpret_cast<JumpTimeFn>(inlineHook(kJumpTimeSite, reinterpret_cast<void*>(&jumpTimeDetour)));
    g_raceTriggers = reinterpret_cast<RaceTriggersFn>(inlineHook(kRaceTriggersSite, reinterpret_cast<void*>(&raceTriggersDetour)));
    g_cacheUpToDate = reinterpret_cast<CacheFn>(inlineHook(kCacheUpToDateSite, reinterpret_cast<void*>(&cacheUpToDateDetour)));
    g_cacheSave = reinterpret_cast<CacheFn>(inlineHook(kCacheSaveSite, reinterpret_cast<void*>(&cacheSaveDetour)));
    g_baseRgb = reinterpret_cast<BaseRgbFn>(inlineHook(kBaseRgbSite, reinterpret_cast<void*>(&baseRgbDetour)));
    // Environment mods: the answer and the load screen's scope together, or neither (the
    // decoration's scope is the hook above).
    // A site another mod (TMUnlimiter) already jumps away from is fine: inlineHook chains onto it.
    {
        const auto hookable = [](const InlineSite& site) {
            if (prologueMatches(site)) return true;
            const BYTE* code = reinterpret_cast<const BYTE*>(rebase(g_build->sites[site.id]));
            return readable(code, 6) && (code[0] == 0xE9 || code[0] == 0xEB || (code[0] == 0xFF && code[1] == 0x25) || (code[0] == 0x68 && code[5] == 0xC3));
        };
        const bool desc = hookable(kModPackDescSite), progress = hookable(kLoadProgressSite);
        const bool manager = readable(reinterpret_cast<const void*>(rebase(g_build->packManager)), 4);
        if (g_loadDecoration && desc && progress && manager) {
            g_modPackDesc = reinterpret_cast<ModPackDescFn>(inlineHook(kModPackDescSite, reinterpret_cast<void*>(&modPackDescDetour)));
            g_loadProgress = reinterpret_cast<LoadProgressFn>(inlineHook(kLoadProgressSite, reinterpret_cast<void*>(&loadProgressDetour)));
            if (!g_modPackDesc || !g_loadProgress) TMVS_LOG("modpack: hooking failed (GetModPackDesc %s, LoadProgress %s): resource packs off", g_modPackDesc ? "ok" : "no", g_loadProgress ? "ok" : "no");
        } else {
            const BYTE* a = reinterpret_cast<const BYTE*>(rebase(g_build->sites[kModPackDesc]));
            const BYTE* b = reinterpret_cast<const BYTE*>(rebase(g_build->sites[kLoadProgress]));
            BYTE fa[8] = {}, fb[8] = {};
            if (readable(a, 8)) memcpy(fa, a, 8);
            if (readable(b, 8)) memcpy(fb, b, 8);
            TMVS_LOG("modpack: the game's mod code is not where expected: resource packs off (decoration hook %s, GetModPackDesc %s [%02x %02x %02x %02x %02x %02x %02x %02x], LoadProgress %s [%02x %02x %02x %02x %02x %02x %02x %02x], pack manager %s)",
                     g_loadDecoration ? "ok" : "missing", desc ? "ok" : "differs", fa[0], fa[1], fa[2], fa[3], fa[4], fa[5], fa[6], fa[7],
                     progress ? "ok" : "differs", fb[0], fb[1], fb[2], fb[3], fb[4], fb[5], fb[6], fb[7], manager ? "ok" : "unreadable");
        }
    }
    // The export's file: all six or none (a frame written without the open would go nowhere).
    {
        const struct {
            const InlineSite* site;
            void* detour;
            void** original;
        } avi[] = {{&kAviOpenSite, reinterpret_cast<void*>(&aviOpenDetour), reinterpret_cast<void**>(&g_aviOpen)},
                   {&kAviVideoOpenSite, reinterpret_cast<void*>(&aviVideoOpenDetour), reinterpret_cast<void**>(&g_aviVideoOpen)},
                   {&kAviVideoWriteSite, reinterpret_cast<void*>(&aviVideoWriteDetour), reinterpret_cast<void**>(&g_aviVideoWrite)},
                   {&kAviAudioOpenSite, reinterpret_cast<void*>(&aviAudioOpenDetour), reinterpret_cast<void**>(&g_aviAudioOpen)},
                   {&kAviAudioWriteSite, reinterpret_cast<void*>(&aviAudioWriteDetour), reinterpret_cast<void**>(&g_aviAudioWrite)},
                   {&kAviDestroySite, reinterpret_cast<void*>(&aviDestroyDetour), reinterpret_cast<void**>(&g_aviDestroy)}};
        bool all = true;
        for (const auto& a : avi) all = all && prologueMatches(*a.site);
        if (all) {
            for (const auto& a : avi) *a.original = inlineHook(*a.site, a.detour);
            // The read-back's phase: only where RenderFrameEnd writes exactly this global.
            const BYTE* check = reinterpret_cast<const BYTE*>(rebase(g_build->slots[kFrameEnd]) + kReadPhaseCheck);
            const uint32_t phase = static_cast<uint32_t>(rebase(g_build->videoReadPhase));
            if (readable(check, 6) && check[0] == 0x89 && check[1] == 0x2d && memcmp(check + 2, &phase, 4) == 0)
                g_readPhase = reinterpret_cast<volatile LONG*>(rebase(g_build->videoReadPhase));
            else
                TMVS_LOG("engine: RenderFrameEnd's read-back phase not where expected: the game's read-back stays");
        } else {
            TMVS_LOG("engine: the video export's file writer does not match this executable: MP4 export off");
        }
    }
    g_setDov = reinterpret_cast<SetDovFn>(patchCall(g_build->moonDirectionCall, g_build->setDov, reinterpret_cast<void*>(&moonDirectionDetour),
                                                    "CMotionManagerWeathers::UpdateAsync (moon direction)"));
    g_setBaseRgb = reinterpret_cast<SetBaseRgbFn>(patchCall(g_build->moonColorCall, g_build->setBaseRgb, reinterpret_cast<void*>(&moonColorDetour),
                                                            "CMotionManagerWeathers::UpdateAsync (moon colour)"));
    patchFx(0, reinterpret_cast<void*>(&bloomCanActiveDetour));
    patchFx(1, reinterpret_cast<void*>(&colorsCanActiveDetour));
    g_active = true;
    TMVS_LOG("engine: TrackMania %s, CVisionViewportDx9 hooks installed (module base %p)", g_build->name, GetModuleHandleW(nullptr));
    return true;
}

bool active() {
    return g_active;
}

GpuSync gpuSync() {
    GpuSync sync;
    const size_t ring = syncRingOffset();
    const BYTE* v = static_cast<const BYTE*>(g_syncViewport);
    if (!ring || !v || !readable(v + ring, kSyncFlagAfterRing + sizeof(int))) return sync;
    const unsigned count = *reinterpret_cast<const unsigned*>(v + ring);
    const int flag = *reinterpret_cast<const int*>(v + ring + kSyncFlagAfterRing);
    if (count > 256) return sync; // not a ring (SyncGpuInit allows up to 256)
    sync.known = true;
    sync.none = count == 0;
    sync.frames = count > 0 ? static_cast<int>(count) - 1 : 0;
    sync.half = flag != 0;
    return sync;
}

const char* gpuSyncName(const GpuSync& sync) {
    if (!sync.known) return "?";
    if (sync.none) return "None";
    static const char* const kNames[2][4] = {{"Immediate", "1 Frame", "2 Frames", "3 Frames"},
                                             {"Half a frame", "1 Frame & Half", "2 Frames & Half", "3 Frames & Half"}};
    if (sync.frames < 0 || sync.frames > 3) return sync.half ? "more than 3 frames & half" : "more than 3 frames";
    return kNames[sync.half ? 1 : 0][sync.frames];
}

void* viewportDevice() {
    if (!g_build || !g_frameViewport) return nullptr;
    void* device = nullptr;
    __try {
        device = *reinterpret_cast<void* const*>(static_cast<const BYTE*>(g_frameViewport) + kViewportDevice);
        // A device: its method table readable, with code in a module (d3d9.dll or a wrapper's).
        if (device) {
            void* const* table = *reinterpret_cast<void* const* const*>(device);
            if (!table || !table[17]) device = nullptr; // Present
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        device = nullptr;
    }
    return device;
}

void setModPackChooser(ModPackAnswer (*choose)(const ModPackAsk& ask)) {
    g_chooseModPack = choose;
}

bool modPacksHooked() {
    return g_modPackDesc != nullptr;
}

std::string modPackStatus() {
    return g_modPackStatus;
}

bool modPackKnown(const char* environment, const std::wstring& file) {
    if (!g_modPackDesc) return false;
    const std::wstring tail = modTail(environment, file);
    return findPack(tail.c_str(), tail.size()) != nullptr;
}

ModPackLive modPackLive() {
    ModPackLive live;
    void* challenge = currentChallenge();
    if (!challenge || !liveSwitchReady()) return live;
    void* shown = nullptr;
    if (!shownPack(challenge, &shown)) return live;
    void* wanted = nullptr;
    std::string line;
    if (!decideModPack(challenge, gameModPack(challenge), false, &wanted, line, live.environment, live.wanted)) return live;
    wchar_t name[512] = {};
    live.shown = shown && packName(shown, name, 512) ? shortPackName(name) : std::string("none");
    live.possible = true;
    live.differs = wanted != shown;
    return live;
}

bool applyModPackNow(std::string& status) {
    void* challenge = currentChallenge();
    if (!challenge || !liveSwitchReady()) {
        status = challenge ? "Not now (a map is loading)." : "No map loaded.";
        return false;
    }
    void* shown = nullptr;
    if (!shownPack(challenge, &shown)) {
        status = "The loaded textures are not this map's.";
        TMVS_LOG("modpack: live: the loaded articles belong to another environment, nothing switched");
        return false;
    }
    void* wanted = nullptr;
    std::string line, environment, wantedName;
    if (!decideModPack(challenge, gameModPack(challenge), false, &wanted, line, environment, wantedName)) {
        status = "The map doesn't look as expected.";
        return false;
    }
    wchar_t name[512] = {};
    const std::string shownName = shown && packName(shown, name, 512) ? shortPackName(name) : std::string("none");
    if (wanted == shown) {
        status = environment + ": " + shownName + " already.";
        return true;
    }
    LiveSwap swap;
    swap.from = shown;
    swap.to = wanted;
    char why[128] = "";
    const DWORD start = GetTickCount();
    const bool ok = swapSkin(challenge, swap, why, sizeof(why));
    const DWORD ms = GetTickCount() - start;
    if (!ok) {
        TMVS_LOG("modpack: live: %s: %s -> %s failed: %s (%d textures swapped before)", environment.c_str(), shownName.c_str(), wantedName.c_str(), why,
                 swap.swapped);
        status = std::string("Failed: ") + why + ".";
        if (swap.swapped == 0) return false;
    }
    // The loaded articles show the new pack now: the next map with it keeps them, one with
    // another pack loads them again (CGameCtnArticle::PrepareCacheForLoading compares this).
    setShownPack(wanted);
    TMVS_LOG("modpack: live: %s: %s -> %s: %d textures swapped, %d already right, %d failed (%d files in the skin's folders, %lu ms)",
             environment.c_str(), shownName.c_str(), wantedName.c_str(), swap.swapped, swap.unchanged, swap.failed, swap.files,
             static_cast<unsigned long>(ms));
    char text[256];
    snprintf(text, sizeof(text), "%s: %s, %d textures switched%s.", environment.c_str(), wantedName.c_str(), swap.swapped,
             swap.failed ? (", " + std::to_string(swap.failed) + " failed").c_str() : "");
    status = text;
    g_modPackStatus = line + " (switched live)";
    return ok;
}

void setNightAtLoad(bool (*decide)(float dayTime)) {
    g_wantNight = decide;
}

float mapDayTime() {
    return g_mapDayTime;
}

bool mapLitAtNight() {
    return g_nightForced;
}

void setMoonAtLoad(bool (*decide)(float dayTime, bool litAtNight, MoonLight& moon)) {
    g_moonAtLoad = decide;
}

bool moonReplaced() {
    return g_moonMode != 0 && g_moonApplied;
}

bool relightNight(bool night) {
    if (night == g_nightForced) return true;
    if (!g_jumpTime || !g_weather || g_weatherTime < 0.0f || g_mapDayTime < 0.0f || !readable(g_weather, 0x30)) return false;
    g_nightForced = night;
    // The lightmap stays as it was baked: a moon changed at load ends with the night (back to
    // the game's light by day); one switched on now is the game's own until the next map.
    if (!night && g_moonMode != 0) {
        g_moonMode = 0;
        g_moonApplied = false;
    }
    TMVS_LOG("engine: real night %s during the map: weather %p to time of day %.3f", night ? "on" : "off", g_weather,
             night ? 0.0f : g_weatherTime);
    __try {
        g_jumpTime(g_weather, nullptr, night ? 0.0f : g_weatherTime);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_weather = nullptr;
        return false;
    }
    if (night) noteNightClock();
    else g_nightClock = -1.0f;
    if (lightmapStale())
        TMVS_LOG("engine: the lightmap stays as baked at load (%s light): its shadows fit again after the map is loaded again",
                 g_bakedAtNight ? "the night's" : "the day's");
    return true;
}

bool lightmapStale() {
    return g_mapDayTime >= 0.0f && g_sceneChallenge && !g_bakeFromCache && g_bakedAtNight != g_nightForced;
}

bool keepNight(bool fix) {
    if (!g_nightForced || !g_jumpTime || g_nightClock < 0.0f) return false;
    float async = 0.0f, timed = 0.0f, speed = 0.0f;
    int mode = 0;
    if (!weatherClock(async, timed, mode, speed)) return false;
    // Around the clock: 0.99 and 0.01 are 0.02 apart.
    auto apart = [](float a, float b) {
        const float d = fabsf(a - b);
        return d < 0.5f ? d : 1.0f - d;
    };
    const float movedTimed = apart(timed, g_nightClock), movedAsync = g_nightClockAsync >= 0.0f ? apart(async, g_nightClockAsync) : 0.0f;
    const float moved = movedTimed > movedAsync ? movedTimed : movedAsync;
    if (moved < 0.01f) return false; // a quarter of an hour of the game's day
    // At most one jump a second: a clock that doesn't come back within 0.01 (or a replay that keeps
    // setting it) would otherwise jump the weather every frame.
    const DWORD now = GetTickCount();
    if (fix && g_nightJumps > 0 && now - g_nightJumpTick < 1000) return false;
    if (g_nightLogged < 20) {
        g_nightLogged++;
        TMVS_LOG("engine: the weather's time of day moved away from the forced midnight (%.3f -> timed %.3f, async %.3f; clock mode %d, speed %.3f, "
                 "cinematic %d)%s",
                 g_nightClock, timed, async, mode, speed, cinematicActive() ? 1 : 0, fix ? ": back to midnight" : "");
    }
    if (!fix) return false;
    __try {
        g_jumpTime(g_weather, nullptr, 0.0f); // the original (trampoline): the detour doesn't see it
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_weather = nullptr;
        return false;
    }
    // Where the clocks are now is the midnight to keep (the next frame compares with this).
    noteNightClock();
    g_nightJumps++;
    g_nightJumpTick = now;
    return true;
}

void flareCounts(unsigned& other, unsigned& sun, unsigned& hidden) {
    other = static_cast<unsigned>(InterlockedExchange(&g_flares[0], 0));
    sun = static_cast<unsigned>(InterlockedExchange(&g_flares[1], 0));
    hidden = static_cast<unsigned>(InterlockedExchange(&g_flares[2], 0));
}

const CameraInfo& currentCamera() {
    return g_camera;
}

// The minimap's block reading (misc/blockmesh.cpp, misc/meshread.h). TMNF from its map file's symbols
// (Ghidra); TMUF ported with tools/port_address.py (each function confirmed over 256 bytes; the two tree
// vtables ported by their GetChild slot, slot 31 read from the TMUF vtable; s_Declarations from
// StaticSetStream01Decl's mov ecx, imm32 at the same place in the ported function). Per build:
// CPlugTree's child count and GetChild, CPlugTreeVisualMip's, LoadAndPrepareGeometry_Static,
// _StaticVisualSplits, _StaticSubVisuals, s_Declarations.
namespace {
struct MeshReadAddresses {
    uintptr_t treeChildCount, treeGetChild, mipChildCount, mipGetChild, geometryStatic, geometrySplits, geometrySubVisuals, declarations;
};
constexpr MeshReadAddresses kMeshReadAddresses[] = {
    {0x0075d060, 0x00848790, 0x0086aac0, 0x0086aea0, 0x0097c0d0, 0x0097c190, 0x0097be50, 0x00d75ae4}, // Nations Forever
    {0x00849580, 0x008488e0, 0x0086b260, 0x0086b5e0, 0x0097bdc0, 0x0097be80, 0x0097bb40, 0x00d77144}, // United Forever
};
static_assert(sizeof(kMeshReadAddresses) / sizeof(kMeshReadAddresses[0]) == sizeof(kBuilds) / sizeof(kBuilds[0]), "one entry per build");

// The 2006 engine games' renderer (misc/meshread.h: eswcLayout, sunriseLayout, with the addresses found).
const misc::meshread::Layout* legacyMeshLayout(legacy::Game game) {
    static const misc::meshread::Layout eswc = misc::meshread::eswcLayout();
    static const misc::meshread::Layout sunrise = misc::meshread::sunriseLayout(false);
    static const misc::meshread::Layout original = misc::meshread::sunriseLayout(true);
    switch (game) {
    case legacy::Game::Eswc: return &eswc;
    case legacy::Game::Sunrise: return &sunrise;
    case legacy::Game::Original: return &original;
    default: return nullptr;
    }
}
} // namespace

bool meshLayout(misc::meshread::Layout& out) {
    if (g_legacy) {
        const misc::meshread::Layout* l = legacyMeshLayout(g_legacy->game);
        if (!l) return false;
        out = *l;
        out.treeChildCount = rebase(out.treeChildCount);
        out.treeGetChild = rebase(out.treeGetChild);
        out.mipChildCount = rebase(out.mipChildCount);
        out.mipGetChild = rebase(out.mipGetChild);
        out.geometryStatic = rebase(out.geometryStatic);
        out.geometrySplits = rebase(out.geometrySplits);
        out.geometrySubVisuals = rebase(out.geometrySubVisuals);
        if (out.geometryStreams) out.geometryStreams = rebase(out.geometryStreams);
        out.declarations = rebase(out.declarations);
        return true;
    }
    if (!g_build) return false;
    const MeshReadAddresses& a = kMeshReadAddresses[g_build - kBuilds];
    out = misc::meshread::foreverLayout();
    out.treeChildCount = rebase(a.treeChildCount);
    out.treeGetChild = rebase(a.treeGetChild);
    out.mipChildCount = rebase(a.mipChildCount);
    out.mipGetChild = rebase(a.mipGetChild);
    out.geometryStatic = rebase(a.geometryStatic);
    out.geometrySplits = rebase(a.geometrySplits);
    out.geometrySubVisuals = rebase(a.geometrySubVisuals);
    out.declarations = rebase(a.declarations);
    return true;
}

bool stadium() {
    if (g_legacy) return g_legacy->stadiumOnly; // TrackMania Nations ESWC has only Stadium; Sunrise and Original have no Stadium
    if (g_environment[0]) return strcmp(g_environment, "Stadium") == 0;
    return g_build == &kBuilds[0]; // Nations Forever has nothing else
}

bool waterHeights(float& blockY, float& seaY) {
    if (!g_mapLoaded) return false;
    // Water blocks only exist in Stadium; elsewhere a surface at their height is no water.
    blockY = seaY = stadium() ? kBlockWaterY : -1e30f; // no sea: both the same
    // The sea level alone is no proof of water: on Rally it is the level of the flat ground
    // (28 m), and every road there became a mirror. Only a water plane the game is drawing
    // the reflection of right now counts.
    float y = 0.0f;
    const bool plane = g_lastWater != 0 && GetTickCount() - g_lastWater < 2000 && levelPlaneHeight(g_waterPlaneEq, y);
    if (plane) seaY = y;
    // Once per map: the first water plane (my log tells which maps have one).
    static long s_loggedMap = -1;
    if (plane && s_loggedMap != g_mapLoads) {
        s_loggedMap = g_mapLoads;
        TMVS_LOG("engine: water plane at %.2f (sea level %.2f)", y, g_seaLevel);
    }
    return true;
}

int mapLoads() {
    return static_cast<int>(g_mapLoads);
}

std::string mapComments() {
    return g_mapComments;
}

namespace {
// The car's position and up axis from the GmIso4 it is drawn with (see carLocation). Inside __try.
bool locationFromIso(const float* iso, float position[3], float up[3]) {
    // GmIso4: a row-major 3x3 (p' = M p + t: its columns are the car's axes), then t.
    for (int i = 0; i < 3; i++) {
        position[i] = iso[9 + i];
        if (!(fabsf(position[i]) < 1e5f)) return false;
    }
    if (up) {
        // The car's up is one column of the 3x3 (the model's y, column 1, if TMNF is like
        // ManiaPlanet). Which one is taken from the car standing level (at the start: one
        // column within 18 degrees of the world's up), its sign with it; until then the world's
        // up. Picked again on every map, and only once the same column and sign held for 30
        // frames: a car on its roof the moment it was first seen made it upside down for the
        // whole session. Logged when it differs from the last pick.
        static int s_axis = -1, s_logged = -1;
        static float s_sign = 1.0f;
        static LONG s_loads = -1;
        static int s_candidate = -1, s_frames = 0;
        if (s_loads != g_mapLoads) {
            s_loads = g_mapLoads;
            s_axis = s_candidate = -1;
            s_frames = 0;
        }
        float column[3][3];
        float length[3];
        for (int c = 0; c < 3; c++) {
            for (int r = 0; r < 3; r++) column[c][r] = iso[r * 3 + c];
            length[c] = sqrtf(column[c][0] * column[c][0] + column[c][1] * column[c][1] + column[c][2] * column[c][2]);
        }
        if (s_axis < 0) {
            int level = -1; // column * 2 + (negated)
            for (int c = 0; c < 3 && level < 0; c++) {
                if (length[c] > 1e-3f && fabsf(column[c][1]) > 0.95f * length[c]) level = c * 2 + (column[c][1] < 0.0f ? 1 : 0);
            }
            s_frames = level >= 0 && level == s_candidate ? s_frames + 1 : (level >= 0 ? 1 : 0);
            s_candidate = level;
            if (s_frames >= 30) {
                s_axis = level / 2;
                s_sign = (level & 1) ? -1.0f : 1.0f;
                if (level != s_logged) {
                    s_logged = level;
                    const int c = s_axis;
                    TMVS_LOG("engine: the car's up is column %d of its matrix%s (columns %.2f %.2f %.2f / %.2f %.2f %.2f / %.2f %.2f %.2f)",
                             c, s_sign < 0.0f ? ", negated" : "", column[0][0], column[0][1], column[0][2], column[1][0], column[1][1],
                             column[1][2], column[2][0], column[2][1], column[2][2]);
                }
            }
        }
        up[0] = 0.0f;
        up[1] = 1.0f;
        up[2] = 0.0f;
        if (s_axis >= 0 && length[s_axis] > 1e-3f && length[s_axis] < 1e3f) {
            for (int r = 0; r < 3; r++) up[r] = column[s_axis][r] * s_sign / length[s_axis];
        }
    }
    return true;
}

// The 2006 engine: the race's local car while the race runs (legacyPoll).
bool legacyCarLocation(float position[3], float up[3]) {
    const void* car = legacyRunningCar();
    if (!car) return false;
    __try {
        const float* iso = legacyLocationHeld(car);
        return iso && locationFromIso(iso, position, up);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
} // namespace

bool carLocation(float position[3], float up[3]) {
    if (g_legacy) return legacyCarLocation(position, up);
    // Only the player of a race that runs now (the hook calls come every frame); the build's
    // own GetInterpolatedLocation in the slot, or nothing is called.
    if (!g_build || !g_build->interpolatedLocation || !g_racePlayer || GetTickCount() - g_racePlayerTick > 300) return false;
    __try {
        const BYTE* gameMobil = *reinterpret_cast<BYTE* const*>(static_cast<const BYTE*>(g_racePlayer) + kPlayerMobil);
        if (!gameMobil || *reinterpret_cast<const int*>(gameMobil + kGameMobilSceneId) == -1) return false;
        void* mobil = *reinterpret_cast<void* const*>(gameMobil + kGameMobilScene);
        if (!mobil) return false;
        void* const* table = *reinterpret_cast<void* const* const*>(mobil);
        if (reinterpret_cast<uintptr_t>(table[kInterpolatedLocationSlot]) != rebase(g_build->interpolatedLocation)) return false;
        using LocationFn = const float*(__fastcall*)(void*, void*, void*);
        const float* iso = reinterpret_cast<LocationFn>(table[kInterpolatedLocationSlot])(mobil, nullptr, nullptr);
        if (!iso) return false;
        return locationFromIso(iso, position, up);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_racePlayer = nullptr;
        return false;
    }
}

uintptr_t playerCarItem() {
    if (g_legacy || !g_racePlayer || GetTickCount() - g_racePlayerTick > 300) return 0;
    __try {
        const BYTE* gameMobil = *reinterpret_cast<BYTE* const*>(static_cast<const BYTE*>(g_racePlayer) + kPlayerMobil);
        if (!gameMobil) return 0;
        const BYTE* mobil = *reinterpret_cast<const BYTE* const*>(gameMobil + kGameMobilScene);
        return mobil ? *reinterpret_cast<const uintptr_t*>(mobil + 0x28) : 0; // CSceneMobil +0x28: its CHmsItem (docs/ghosts.md)
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

namespace {

// The location a CGameMobil is drawn at (GmIso4: 9 floats, then the position), or null: not in
// the scene, or its vehicle's slot 32 is not this build's GetInterpolatedLocation. vehicle: its
// CSceneMobil. Inside __try (the pointers may be stale).
const float* drawnLocation(const BYTE* gameMobil, void*& vehicle) {
    if (!gameMobil || *reinterpret_cast<const int*>(gameMobil + kGameMobilSceneId) == -1) return nullptr;
    vehicle = *reinterpret_cast<void* const*>(gameMobil + kGameMobilScene);
    if (!vehicle) return nullptr;
    void* const* table = *reinterpret_cast<void* const* const*>(vehicle);
    if (!table || reinterpret_cast<uintptr_t>(table[kInterpolatedLocationSlot]) != rebase(g_build->interpolatedLocation)) return nullptr;
    using LocationFn = const float*(__fastcall*)(void*, void*, void*);
    const float* iso = reinterpret_cast<LocationFn>(table[kInterpolatedLocationSlot])(vehicle, nullptr, nullptr);
    if (!iso) return nullptr;
    for (int i = 0; i < 12; i++) {
        if (!(fabsf(iso[i]) < 1e5f)) return nullptr;
    }
    return iso;
}

// The CGameMobil with this id in the clip's scene, or null.
const BYTE* sceneMobil(const BYTE* scene, DWORD id) {
    if (!scene || id == 0xffffffffu) return nullptr;
    const DWORD count = *reinterpret_cast<const DWORD*>(scene + kSceneMobils);
    const BYTE* const* mobils = *reinterpret_cast<const BYTE* const* const*>(scene + kSceneMobils + 4);
    for (DWORD i = 0; mobils && i < count && i < 4096; i++) {
        if (mobils[i] && *reinterpret_cast<const DWORD*>(mobils[i] + kGameMobilId) == id) return mobils[i];
    }
    return nullptr;
}

// The car a clip player's cameras show: the mobil the game cameras follow, else the local
// player's ghost (ghost id 0), else the first ghost of the clip. Inside __try.
const BYTE* clipCar(const BYTE* clip, int& which) {
    const BYTE* context = *reinterpret_cast<const BYTE* const*>(clip + kClipContext);
    const BYTE* scene = context ? *reinterpret_cast<const BYTE* const*>(context + kContextScene) : nullptr;
    const BYTE* cameras = context ? *reinterpret_cast<const BYTE* const*>(context + kContextCameraSet) : nullptr;
    which = 0;
    if (cameras) {
        if (const BYTE* m = sceneMobil(scene, *reinterpret_cast<const DWORD*>(cameras + kCameraSetFollowed))) return m;
    }
    which = 1;
    if (const BYTE* ghost = *reinterpret_cast<const BYTE* const*>(clip + kClipLocalGhost)) {
        if (const BYTE* m = *reinterpret_cast<const BYTE* const*>(ghost + kGhostMobil)) return m;
    }
    if (const BYTE* m = sceneMobil(scene, *reinterpret_cast<const DWORD*>(clip + kClipLocalMobilId))) return m;
    which = 2;
    const DWORD blocks = *reinterpret_cast<const DWORD*>(clip + kClipGhostBlocks);
    const BYTE* const* block = *reinterpret_cast<const BYTE* const* const*>(clip + kClipGhostBlocks + 4);
    if (blocks && block && block[0]) {
        if (const BYTE* ghost = *reinterpret_cast<const BYTE* const*>(block[0] + kBlockGhost)) {
            return *reinterpret_cast<const BYTE* const*>(ghost + kGhostMobil);
        }
    }
    return nullptr;
}

// The wheels' contact points of a CSceneVehicleCar in the car's axes (right, up, forward; m from
// its drawn position), only while it stands (async speed below 0.5 m/s: the physics state is a
// step behind the drawn car, at speed that would move them). False: not that class in this
// build, not standing, not 4 wheels. Inside __try.
// model: the model's axis for right, up, forward (columns of the car's matrix) and forward's sign.
bool standingWheels(void* vehicle, const float* iso, const float axes[3][3], const int model[3], float forwardSign, float local[4][3]) {
    void* const* table = *reinterpret_cast<void* const* const*>(vehicle);
    if (!g_build->wheelCount || reinterpret_cast<uintptr_t>(table[kWheelCountSlot]) != rebase(g_build->wheelCount) ||
        reinterpret_cast<uintptr_t>(table[kWheelContactSlot]) != rebase(g_build->wheelContact) ||
        reinterpret_cast<uintptr_t>(table[kAsyncSpeedSlot]) != rebase(g_build->asyncSpeed))
        return false;
    const BYTE* car = static_cast<const BYTE*>(vehicle);
    const float* speed = reinterpret_cast<const float*>(car + kVehicleAsyncSpeed);
    if (!(speed[0] * speed[0] + speed[1] * speed[1] + speed[2] * speed[2] < 0.25f)) return false;
    if (*reinterpret_cast<const DWORD*>(car + kVehicleWheels) != 4) return false;
    const BYTE* wheels = *reinterpret_cast<const BYTE* const*>(car + kVehicleWheels + 4);
    if (!wheels) return false;
    // The contact points are in the car's own frame (my test: read as world points they came out
    // as the car's position, 686 / -90 / -170 m, with the track and wheelbase swapped); world
    // points (far from the origin) are still taken as such.
    bool own = true;
    for (int k = 0; k < 4; k++) {
        const float* p = reinterpret_cast<const float*>(wheels + k * kWheelSize + kWheelContact);
        own = own && fabsf(p[0]) < 10.0f && fabsf(p[1]) < 10.0f && fabsf(p[2]) < 10.0f;
    }
    for (int k = 0; k < 4; k++) {
        const float* p = reinterpret_cast<const float*>(wheels + k * kWheelSize + kWheelContact);
        if (own) {
            local[k][0] = p[model[0]];
            local[k][1] = p[model[1]];
            local[k][2] = p[model[2]] * forwardSign;
        } else {
            const float d[3] = {p[0] - iso[9], p[1] - iso[10], p[2] - iso[11]};
            for (int a = 0; a < 3; a++) local[k][a] = d[0] * axes[a][0] + d[1] * axes[a][1] + d[2] * axes[a][2];
        }
    }
    return true;
}

// The Stadium car's tyres (estimates from its model: a long car, the front wheels far ahead of
// the cockpit; the drawn position is about the height of the wheel centres): until the map's own
// car was measured standing at a start.
constexpr float kFrontAxle = 1.7f;     // m ahead of the drawn position
constexpr float kRearAxle = -1.2f;     // m behind it (wheelbase 2.9 m)
constexpr float kHalfTrack = 0.86f;    // half the track (1.72 m)
constexpr float kContactHeight = -0.35f; // the road under the tyres (wheel radius)

} // namespace

bool carPose(CarPose& pose) {
    pose = CarPose();
    // The 2006 engine: the race's local car (legacyPoll); no clip player there.
    const void* legacyCar = g_legacy ? legacyRunningCar() : nullptr;
    if (g_legacy ? !legacyCar : (!g_build || !g_build->interpolatedLocation)) return false;
    const bool race = g_legacy || (g_racePlayer && GetTickCount() - g_racePlayerTick <= 300);
    // Counted in frames (one frame of a 4K export with supersampling takes seconds).
    const bool clip = !race && g_clipPlayer && g_engineFrames - g_clipPlayerFrame <= 3;
    if (!race && !clip) return false;
    const float* iso = nullptr;
    void* vehicle = nullptr;
    int which = -1;
    __try {
        if (g_legacy) {
            iso = legacyLocationHeld(legacyCar);
        } else {
            const BYTE* mobil = race ? *reinterpret_cast<const BYTE* const*>(static_cast<const BYTE*>(g_racePlayer) + kPlayerMobil)
                                     : clipCar(static_cast<const BYTE*>(g_clipPlayer), which);
            iso = drawnLocation(mobil, vehicle);
        }
        if (!iso) return false;
        memcpy(pose.position, iso + 9, sizeof(pose.position));
        float column[3][3], length[3];
        for (int c = 0; c < 3; c++) {
            for (int r = 0; r < 3; r++) column[c][r] = iso[r * 3 + c];
            length[c] = sqrtf(column[c][0] * column[c][0] + column[c][1] * column[c][1] + column[c][2] * column[c][2]);
            if (!(length[c] > 1e-3f && length[c] < 1e3f)) return false;
            for (int r = 0; r < 3; r++) column[c][r] /= length[c];
        }
        // My check of the forward axis from the car's motion: the column the car moves along
        // (within 25 degrees) while it moves 0.3 m or more from one call to the next, counted in
        // races and exports (the replay editor's clock also runs backwards). After 120 such
        // calls, the column with 90 % of them is logged, and taken if it is not +z (my reading
        // of the engine above would be wrong then).
        static float s_last[3] = {};
        static bool s_haveLast = false;
        static int s_votes[6] = {}, s_total = 0;
        static int s_forward = kForwardColumn * 2; // column * 2 + (negated)
        static bool s_decided = false;
        const bool counted = race || g_engineFrames - g_shootFrame <= 3;
        if (s_haveLast && counted && !s_decided) {
            const float d[3] = {pose.position[0] - s_last[0], pose.position[1] - s_last[1], pose.position[2] - s_last[2]};
            const float moved = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (moved > 0.3f && moved < 20.0f) {
                for (int c = 0; c < 3; c++) {
                    const float along = (d[0] * column[c][0] + d[1] * column[c][1] + d[2] * column[c][2]) / moved;
                    if (fabsf(along) > 0.906f) {
                        s_votes[c * 2 + (along < 0.0f ? 1 : 0)]++;
                        s_total++;
                    }
                }
                if (s_total >= 120) {
                    int best = 0;
                    for (int k = 1; k < 6; k++) best = s_votes[k] > s_votes[best] ? k : best;
                    s_decided = true;
                    if (s_votes[best] * 10 >= s_total * 9) s_forward = best;
                    TMVS_LOG("engine: the car's forward from its motion: column %d%s in %d of %d moves (the engine's VehicleFrontSpeedGet: column %d)%s",
                             best / 2, (best & 1) ? " negated" : "", s_votes[best], s_total, kForwardColumn,
                             s_forward == kForwardColumn * 2 ? ", the same: kept"
                                                             : (s_forward == best ? ", NOT the same: the spray takes the measured one"
                                                                                  : ", no clear winner: kept the engine's"));
                }
            }
        }
        memcpy(s_last, pose.position, sizeof(s_last));
        s_haveLast = true;
        const int f = s_forward / 2;
        const float sign = (s_forward & 1) ? -1.0f : 1.0f;
        const int u = f == 1 ? 2 : 1; // the model's y (when it isn't forward)
        const int r = 3 - f - u;
        for (int k = 0; k < 3; k++) {
            pose.forward[k] = column[f][k] * sign;
            pose.up[k] = column[u][k];
            pose.right[k] = column[r][k];
        }
        // The map's car standing (at the start of a race): its tyres' contact points, kept per
        // environment for the session (the export's replays then have them too). Each wheel
        // within 3 cm over 15 calls, and like a car: two ahead, two behind, a pair on each side.
        pose.frontAxle = kFrontAxle;
        pose.rearAxle = kRearAxle;
        pose.halfTrack = kHalfTrack;
        pose.contactHeight = kContactHeight;
        static char s_measuredFor[32] = {};
        static float s_measured[4] = {};
        static float s_sum[4][3] = {}, s_first[4][3] = {};
        static int s_samples = 0;
        static char s_rejectedFor[32] = {};
        if (s_measuredFor[0] && !strcmp(s_measuredFor, g_environment)) {
            memcpy(&pose.frontAxle, s_measured, sizeof(s_measured));
            pose.wheelsMeasured = true;
        } else if (race && g_environment[0]) {
            const float axes[3][3] = {{pose.right[0], pose.right[1], pose.right[2]},
                                      {pose.up[0], pose.up[1], pose.up[2]},
                                      {pose.forward[0], pose.forward[1], pose.forward[2]}};
            float local[4][3];
            const int model[3] = {r, u, f};
            if (standingWheels(vehicle, iso, axes, model, sign, local)) {
                bool steady = true;
                for (int k = 0; k < 4 && s_samples > 0; k++) {
                    for (int a = 0; a < 3; a++) steady = steady && fabsf(local[k][a] - s_first[k][a]) < 0.03f;
                }
                if (!steady || s_samples == 0) {
                    memcpy(s_first, local, sizeof(s_first));
                    memset(s_sum, 0, sizeof(s_sum));
                    s_samples = 0;
                }
                for (int k = 0; k < 4; k++) {
                    for (int a = 0; a < 3; a++) s_sum[k][a] += local[k][a];
                }
                if (++s_samples >= 15) {
                    float m[4][3];
                    for (int k = 0; k < 4; k++) {
                        for (int a = 0; a < 3; a++) m[k][a] = s_sum[k][a] / s_samples;
                    }
                    s_samples = 0;
                    // Front: the two farthest ahead.
                    int order[4] = {0, 1, 2, 3};
                    for (int i = 0; i < 4; i++) {
                        for (int j = i + 1; j < 4; j++) {
                            if (m[order[j]][2] > m[order[i]][2]) {
                                const int t = order[i];
                                order[i] = order[j];
                                order[j] = t;
                            }
                        }
                    }
                    const float* a0 = m[order[0]];
                    const float* a1 = m[order[1]];
                    const float* b0 = m[order[2]];
                    const float* b1 = m[order[3]];
                    const float front = (a0[2] + a1[2]) * 0.5f, rear = (b0[2] + b1[2]) * 0.5f;
                    const float track = (fabsf(a0[0] - a1[0]) + fabsf(b0[0] - b1[0])) * 0.25f;
                    const float height = (a0[1] + a1[1] + b0[1] + b1[1]) * 0.25f;
                    const bool sides = a0[0] * a1[0] < 0.0f && b0[0] * b1[0] < 0.0f;
                    const bool like = sides && front > 0.3f && front < 3.5f && rear < -0.2f && rear > -3.5f && track > 0.4f && track < 1.5f &&
                                      height < 0.2f && height > -1.2f;
                    if (like) {
                        strncpy(s_measuredFor, g_environment, sizeof(s_measuredFor) - 1);
                        s_measured[0] = front;
                        s_measured[1] = rear;
                        s_measured[2] = track;
                        s_measured[3] = height;
                        memcpy(&pose.frontAxle, s_measured, sizeof(s_measured));
                        pose.wheelsMeasured = true;
                    }
                    if (like || strcmp(s_rejectedFor, g_environment)) {
                        if (!like) strncpy(s_rejectedFor, g_environment, sizeof(s_rejectedFor) - 1);
                        TMVS_LOG("engine: the %s car's tyres touch the road (standing, in its axes right/up/forward): %.2f %.2f %.2f, %.2f %.2f %.2f, "
                                 "%.2f %.2f %.2f, %.2f %.2f %.2f -> front axle %+.2f m, rear %+.2f m, half track %.2f m, %.2f m below its "
                                 "position%s",
                                 g_environment, m[0][0], m[0][1], m[0][2], m[1][0], m[1][1], m[1][2], m[2][0], m[2][1], m[2][2], m[3][0],
                                 m[3][1], m[3][2], front, rear, track, -height,
                                 like ? "" : ": not like a car, the spray keeps the Stadium car's estimates");
                    }
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (race) g_racePlayer = nullptr;
        else g_clipPlayer = nullptr;
        return false;
    }
    pose.source = race ? 1 : 2;
    // Once per change: where the pose comes from (the clip's: which car).
    static int s_logged = -1, s_lines = 0;
    const int state = race ? 0 : 1 + which;
    if (state != s_logged && s_lines < 20) {
        s_logged = state;
        s_lines++;
        static const char* const kFrom[] = {"the race's player", "the clip's camera follows (replay editor, export)",
                                            "the clip's local player (no game camera followed one)", "the clip's first ghost"};
        TMVS_LOG("engine: the car's axes come from the car %s; forward %.2f %.2f %.2f, up %.2f %.2f %.2f", kFrom[state], pose.forward[0],
                 pose.forward[1], pose.forward[2], pose.up[0], pose.up[1], pose.up[2]);
    }
    return true;
}

int mapCloses() {
    return static_cast<int>(g_mapCloses);
}

const void* currentMap() {
    // The 2006 engine: its CConstructionChallenge (the misc tools compare it; mapview reads its blocks through legacyMapBlocks).
    if (g_legacy) return g_legacyState.challenge;
    return currentChallenge();
}

namespace {
// CMwId::GetString into `text` (inside __try: no objects to unwind here).
void idTextInto(const void* id, char* text, size_t size) {
    __try {
        if (*static_cast<const uint32_t*>(id) == 0xffffffffu) return;
        const char* name = reinterpret_cast<IdGetStringFn>(rebase(g_build->idGetString))(id, nullptr);
        for (size_t i = 0; name && i + 1 < size && name[i]; i++) text[i] = name[i];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        text[0] = 0;
    }
}
} // namespace

std::string idText(const void* id) {
    if (!g_build || !id) return std::string();
    char text[128] = {};
    idTextInto(id, text, sizeof(text));
    return text;
}

bool raceGhostTimes(std::vector<int>& checkpoints, int& raceTime) {
    checkpoints.clear();
    raceTime = -1;
    if (g_legacy) return false; // the 2006 engine: its ghosts' checkpoint times are not read
    if (!g_build || !g_race || GetTickCount() - g_racePlayerTick > 5000) return false;
    int times[RaceTimes::kMax];
    int count = 0, best = -1;
    __try {
        const BYTE* race = static_cast<const BYTE*>(g_race);
        const DWORD n = *reinterpret_cast<const DWORD*>(race + kRaceGhosts);
        const BYTE* const* ghosts = *reinterpret_cast<const BYTE* const* const*>(race + kRaceGhosts + 4);
        if (n > 64 || (n && !ghosts)) return false;
        for (DWORD i = 0; i < n; i++) {
            const BYTE* g = ghosts[i];
            if (!g) continue;
            const DWORD time = *reinterpret_cast<const DWORD*>(g + kGhostRaceTime);
            const DWORD cps = *reinterpret_cast<const DWORD*>(g + kGhostCheckpoints);
            const DWORD* entries = *reinterpret_cast<const DWORD* const*>(g + kGhostCheckpoints + 4);
            if (time == 0xffffffffu || time == 0 || time > 24u * 3600u * 1000u || cps == 0 || cps > static_cast<DWORD>(RaceTimes::kMax) || !entries) continue;
            if (best >= 0 && static_cast<int>(time) >= best) continue;
            best = static_cast<int>(time);
            count = static_cast<int>(cps);
            for (DWORD k = 0; k < cps; k++) times[k] = static_cast<int>(entries[k * 2]);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (best < 0) return false;
    raceTime = best;
    checkpoints.assign(times, times + count);
    return true;
}

// CGameCtnGhost::StartReplay_Prepare (TMNF 0x005e1620, TMUF 0x005e16b0, the same code over 256 bytes)
// creates the ghost's car through CGameApp::CreatePlayerMobilInstance, sets its item's dynamic type to 2
// (CSceneMobil +0x28 -> CHmsItem::SetDynamicType) and wraps it in a new CGameMobil at ghost +0x90, whose
// +0x14 is that CSceneMobil. Every corpus the car is drawn through carries this item (CHmsCorpus +0x48).
constexpr size_t kSceneMobilItem = 0x28;

int raceGhostItems(uintptr_t* out, int max) {
    if (g_legacy || !g_build || !g_race || GetTickCount() - g_racePlayerTick > 300) return 0;
    int n = 0;
    __try {
        const BYTE* race = static_cast<const BYTE*>(g_race);
        const DWORD count = *reinterpret_cast<const DWORD*>(race + kRaceGhosts);
        const BYTE* const* ghosts = *reinterpret_cast<const BYTE* const* const*>(race + kRaceGhosts + 4);
        if (count > 64 || (count && !ghosts)) return 0;
        for (DWORD i = 0; i < count && n < max; i++) {
            if (!ghosts[i]) continue;
            const BYTE* gameMobil = *reinterpret_cast<const BYTE* const*>(ghosts[i] + kGhostMobil);
            if (!gameMobil) continue;
            const BYTE* scene = *reinterpret_cast<const BYTE* const*>(gameMobil + kGameMobilScene);
            if (!scene) continue;
            const uintptr_t item = *reinterpret_cast<const uintptr_t*>(scene + kSceneMobilItem);
            if (item) out[n++] = item;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return n;
}

int raceGhostPositions(float (*out)[3], int max) {
    if (g_legacy || !g_build || !g_build->interpolatedLocation || !g_race || GetTickCount() - g_racePlayerTick > 300) return 0;
    int n = 0;
    __try {
        const BYTE* race = static_cast<const BYTE*>(g_race);
        const DWORD count = *reinterpret_cast<const DWORD*>(race + kRaceGhosts);
        const BYTE* const* ghosts = *reinterpret_cast<const BYTE* const* const*>(race + kRaceGhosts + 4);
        if (count > 64 || (count && !ghosts)) return 0;
        for (DWORD i = 0; i < count && n < max; i++) {
            if (!ghosts[i]) continue;
            void* vehicle = nullptr;
            const float* iso = drawnLocation(*reinterpret_cast<const BYTE* const*>(ghosts[i] + kGhostMobil), vehicle);
            if (!iso) continue;
            for (int k = 0; k < 3; k++) out[n][k] = iso[9 + k];
            n++;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return n;
}

namespace {
// The vehicle's async world speed (inside __try): only a CSceneVehicleCar of this build.
bool vehicleSpeed(const BYTE* player, float& speed) {
    __try {
        const BYTE* gameMobil = *reinterpret_cast<const BYTE* const*>(player + kPlayerMobil);
        if (!gameMobil || *reinterpret_cast<const int*>(gameMobil + kGameMobilSceneId) == -1) return false;
        const BYTE* vehicle = *reinterpret_cast<const BYTE* const*>(gameMobil + kGameMobilScene);
        if (!vehicle) return false;
        void* const* table = *reinterpret_cast<void* const* const*>(vehicle);
        if (!table || reinterpret_cast<uintptr_t>(table[kAsyncSpeedSlot]) != rebase(g_build->asyncSpeed)) return false;
        const float* v = reinterpret_cast<const float*>(vehicle + kVehicleAsyncSpeed);
        speed = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        return speed < 1000.0f;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
} // namespace

bool carSpeed(float& metresPerSecond) {
    metresPerSecond = 0.0f;
    if (g_legacy) {
        // The car's world speed (g_legacy->corpusDyna): its body's state, m/s.
        const void* car = legacyRunningCar();
        if (!car) return false;
        __try {
            const BYTE* item = *reinterpret_cast<const BYTE* const*>(static_cast<const BYTE*>(car) + g_legacy->mobilItem);
            if (!item || *reinterpret_cast<const DWORD*>(item + g_legacy->itemCorpora) == 0) return false;
            const BYTE* corpus = **reinterpret_cast<const BYTE* const* const*>(item + g_legacy->itemCorpora + 4);
            const BYTE* dyna = corpus ? *reinterpret_cast<const BYTE* const*>(corpus + g_legacy->corpusDyna) : nullptr;
            const BYTE* state = dyna ? *reinterpret_cast<const BYTE* const*>(dyna + g_legacy->dynaState) : nullptr;
            if (!state) return false;
            const float* v = reinterpret_cast<const float*>(state + g_legacy->stateSpeed);
            metresPerSecond = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            return metresPerSecond < 1000.0f;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }
    if (!g_build || !g_build->asyncSpeed || !g_racePlayer || GetTickCount() - g_racePlayerTick > 300) return false;
    return vehicleSpeed(static_cast<const BYTE*>(g_racePlayer), metresPerSecond);
}

std::string currentMapUid() {
    if (g_legacy) return g_legacyState.challenge ? std::string(g_legacyMapUid) : std::string();
    const BYTE* challenge = static_cast<const BYTE*>(currentChallenge());
    return challenge ? idText(challenge + kChallengeUid) : std::string();
}

std::string loadingMapUid() {
    if (g_legacy || !g_loadingChallenge) return std::string();
    return idText(static_cast<const BYTE*>(g_loadingChallenge) + kChallengeUid);
}

namespace {
// --- The minimap on the 2006 engine (read only) ---------------------------------------------------------
// The map's blocks. Read from each exe's code (static, 2026-12-08), the same in all three games:
// CConstructionChallenge::Blocks (+0x74, {count, data}: the reflection records in LegacyEngine::minimap) holds
// CConstructionBlock (class 0x24007000): +0x24 its info, +0x28 its units (a CFastArray: its vtable, +0x2c the
// count, +0x30 the data), +0x38 its coordinate (x, y, z in grid cells), +0x44 its direction, +0x4c its flags.
// The block's copy constructor copies exactly these (ESWC 0x006e1f70, Sunrise 0x007f7ca0, Original
// 0x007f61f0), its chunk reader fills them (ESWC 0x006e1870: +0x44, then +0x38, +0x3c, +0x40). A unit
// (CConstructionBlockUnit, class 0x24008000; 0x40 bytes in ESWC, 0x3c in Sunrise and Original: their copy
// constructors 0x006e0420, 0x007f4970, 0x007f2ec0) holds its block at +0x14 and its offset (x, y, z, already
// turned with the block) at +0x2c: its cell is the block's coordinate plus that offset (ESWC 0x006e0560 adds
// them). The map makes a unit for each cell when it places a block (ESWC 0x006fa040: the info's unit
// offsets turned by the block's direction at 0x006e50a0, the unit made at 0x006e02e0 and handed to
// CConstructionBlock::AddUnit 0x006e2a70, which appends to +0x2c/+0x30), the pillars under it included. My
// census of 2026-11-12/13 (tools/tm-re census logs) read the block list and the coordinates at +0x38 on
// ESWC's and Sunrise's maps: 1101 and 1166 Stadium blocks, all CConstructionBlock, cells 12..21 across.
// The cell size: CConstructionChallenge::Collection -> CConstructionCollection::SquareSize, SquareHeight
// (Stadium 32 and 8 m as on Forever; the other environments their own).
constexpr DWORD kLegacyUnit = 0x24008000, kLegacyCollection = 0x24004000, kLegacyReplayRecord = 0x2403f000;
constexpr size_t kLegacyBlockInfo = 0x24, kLegacyBlockUnits = 0x2c, kLegacyBlockCoord = 0x38;
constexpr size_t kLegacyUnitBlock = 0x14, kLegacyUnitOffset = 0x2c;
constexpr uint32_t kLegacyMaxBlocks = 100000, kLegacyMaxUnits = 128;

struct LegacyBlockRead {
    const void* info = nullptr;
    int n = 0;          // cells
    bool units = false; // from its units (false: its own cell only)
    int cells[kLegacyMaxUnits][3];
};

// One block, inside SEH. False: not a block, or a unit that isn't its (the game's memory isn't what I read).
bool legacyReadBlock(const BYTE* block, LegacyBlockRead& out) {
    __try {
        if (legacyClassId(block) != kLegacyBlock) return false;
        out.info = legacyAt<const void*>(block, kLegacyBlockInfo);
        const int x = legacyAt<int>(block, kLegacyBlockCoord), y = legacyAt<int>(block, kLegacyBlockCoord + 4),
                  z = legacyAt<int>(block, kLegacyBlockCoord + 8);
        const uint32_t count = legacyAt<uint32_t>(block, kLegacyBlockUnits);
        const BYTE* const* units = legacyAt<const BYTE* const*>(block, kLegacyBlockUnits + 4);
        if (count > kLegacyMaxUnits || (count && !units)) return false;
        out.n = 0;
        out.units = count > 0;
        for (uint32_t i = 0; i < count; i++) {
            const BYTE* u = units[i];
            if (legacyClassId(u) != kLegacyUnit || legacyAt<const BYTE*>(u, kLegacyUnitBlock) != block) return false;
            out.cells[out.n][0] = x + legacyAt<int>(u, kLegacyUnitOffset);
            out.cells[out.n][1] = y + legacyAt<int>(u, kLegacyUnitOffset + 4);
            out.cells[out.n][2] = z + legacyAt<int>(u, kLegacyUnitOffset + 8);
            out.n++;
        }
        if (count == 0) {
            out.cells[0][0] = x;
            out.cells[0][1] = y;
            out.cells[0][2] = z;
            out.n = 1;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The info's file name (its CSystemFidFile's FileName, "StadiumRoadMain.TMEDRoad.Gbx"), inside SEH.
bool legacyInfoFileName(const void* info, wchar_t* out, size_t size) {
    out[0] = L'\0';
    __try {
        if (!info) return false;
        const BYTE* fid = legacyAt<const BYTE*>(info, kLegacyNodFid);
        return fid && legacyClassId(fid) == kLegacyFidFile && legacyFastString(fid + kLegacyFidName, out, size);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The map's block list and its cell size, inside SEH. False: not readable or not the game's classes.
bool legacyReadMapHead(const void* challenge, uint32_t& count, uintptr_t& data, float& size, float& height) {
    const LegacyEngine& e = *g_legacy;
    __try {
        if (!legacyIs(challenge, kLegacyChallenge)) return false;
        count = legacyAt<uint32_t>(challenge, kLegacyChallengeBlocks);
        data = legacyAt<uintptr_t>(challenge, kLegacyChallengeBlocks + 4);
        const void* collection = legacyAt<const void*>(challenge, e.minimap.challengeCollection);
        if (legacyClassId(collection) != kLegacyCollection) return false;
        size = legacyAt<float>(collection, e.minimap.collectionSquareSize);
        height = legacyAt<float>(collection, e.minimap.collectionSquareSize + 4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool legacyReadPointer(uintptr_t at, uintptr_t& value) {
    __try {
        value = *reinterpret_cast<const uintptr_t*>(at);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The replay's car. The app's ReplayRecord (CConstructionReplayRecord) holds its ghosts (CConstructionGhost,
// a CGameGhost); while the replay plays, each ghost's ReplayMobil is the car the game draws for it (the
// CSceneToyVehicleTrackMania whose location legacyLocation reads, as the race's cars). The replay editor's
// GhostRefIndex says which ghost it follows. Inside SEH: the car's GmIso4 into `iso`, which ghost.
// Why no car was found (the log): 0 found, 1 no replay record, 2 no ghosts in it, 3 no ghost of its class,
// 4 no ReplayMobil of the car's class (carClass: the last one met), 5 the car's place not readable, 6 not readable.
bool legacyReplayCarRead(const LegacyState& s, float iso[12], int& which, int& ghostCount, int& reason, DWORD& carClass) {
    const LegacyEngine& e = *g_legacy;
    reason = 6;
    __try {
        const BYTE* record = legacyAt<const BYTE*>(s.game, e.minimap.gameReplayRecord);
        reason = 1;
        if (!legacyIsKind(record, kLegacyReplayRecord)) return false;
        const uint32_t count = legacyAt<uint32_t>(record, e.minimap.recordGhosts);
        const BYTE* const* ghosts = legacyAt<const BYTE* const*>(record, e.minimap.recordGhosts + 4);
        reason = 2;
        if (!ghosts || count == 0 || count > 64) return false;
        ghostCount = static_cast<int>(count);
        reason = 3;
        int ref = -1;
        if (s.replayEditor) {
            const void* editor = legacyAt<const void*>(s.game, e.gameEditor);
            if (legacyIs(editor, kLegacyReplayEditor)) ref = legacyAt<int>(editor, e.minimap.editorGhostRef);
        }
        for (int k = -1; k < static_cast<int>(count); k++) {
            const int i = k < 0 ? ref : k;
            if (i < 0 || i >= static_cast<int>(count) || (k >= 0 && i == ref)) continue;
            const BYTE* ghost = ghosts[i];
            if (!legacyIs(ghost, kLegacyGhost)) continue;
            const void* car = legacyAt<const void*>(ghost, e.ghostMobil);
            if (!legacyIs(car, kLegacyCar)) {
                if (reason < 4) reason = 4, carClass = legacyClassId(car);
                continue;
            }
            const float* location = legacyLocation(car);
            if (!location) {
                reason = 5;
                continue;
            }
            memcpy(iso, location, 12 * sizeof(float));
            which = i;
            reason = 0;
            return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
} // namespace

bool legacyMapBlockList(uint32_t& count, uintptr_t& data) {
    count = 0;
    data = 0;
    float size = 0.0f, height = 0.0f;
    return g_legacy && g_legacyState.challenge && legacyReadMapHead(g_legacyState.challenge, count, data, size, height);
}

std::string legacyBlockName(uintptr_t block) {
    if (!g_legacy || !block) return std::string();
    uintptr_t info = 0;
    if (!legacyReadPointer(block + kLegacyBlockInfo, info)) return std::string();
    wchar_t file[128];
    return legacyInfoFileName(reinterpret_cast<const void*>(info), file, 128) ? misc::minimap::blockName(file) : std::string();
}

bool legacyMapBlocks(LegacyMapBlocks& out) {
    out = LegacyMapBlocks();
    if (!g_legacy || !g_legacyState.challenge) return false;
    static int s_lines = 0;
    if (!legacyReadMapHead(g_legacyState.challenge, out.count, out.data, out.cellSize, out.cellHeight)) {
        if (s_lines++ < 10) TMVS_LOG("engine (%s): minimap: the map's blocks or its collection are not as I read them: no minimap", g_legacy->tag);
        return false;
    }
    if (!(out.cellSize >= 1.0f && out.cellSize <= 256.0f) || !(out.cellHeight >= 0.5f && out.cellHeight <= 128.0f) || out.count > kLegacyMaxBlocks ||
        (out.count && !out.data)) {
        if (s_lines++ < 10)
            TMVS_LOG("engine (%s): minimap: the map's cell size %.2f x %.2f m or its %u blocks don't look like the game's: no minimap", g_legacy->tag,
                     out.cellSize, out.cellHeight, out.count);
        return false;
    }
    std::unordered_map<const void*, int> named;
    LegacyBlockRead* read = new LegacyBlockRead; // 1.5 KB of cells, off the stack
    wchar_t file[128];
    for (uint32_t i = 0; i < out.count; i++) {
        uintptr_t block = 0;
        if (!legacyReadPointer(out.data + 4 * i, block) || !block || !legacyReadBlock(reinterpret_cast<const BYTE*>(block), *read)) {
            out.unreadable++;
            continue;
        }
        auto it = named.find(read->info);
        if (it == named.end()) {
            legacyInfoFileName(read->info, file, 128);
            out.names.push_back(misc::minimap::blockName(file));
            it = named.emplace(read->info, static_cast<int>(out.names.size()) - 1).first;
        }
        LegacyMapBlocks::Block b;
        b.name = it->second;
        b.firstCell = static_cast<int>(out.cells.size() / 3);
        b.cellCount = read->n;
        for (int c = 0; c < read->n; c++) out.cells.insert(out.cells.end(), read->cells[c], read->cells[c] + 3);
        if (!read->units) out.originOnly++;
        out.blocks.push_back(b);
    }
    delete read;
    return true;
}

bool legacyReplayShown() {
    if (!g_legacy) return false;
    const LegacyState& s = g_legacyState;
    // Driven: the race's local car while its clock runs, the local player's run still running (a paused race),
    // or any online race (CTrackManiaRaceNet*: a server's replay or podium is still the race, never the minimap).
    const bool online = legacyOnlineRace(s);
    // A replay under a race: its car is the race's (or there is none), so nobody drives (legacyReplayInRace).
    const bool inRace = legacyReplayInRace();
    const bool driven = !inRace && (legacyRunningCar() != nullptr || (s.race && s.info && s.infoState == kLegacyStateRunning) || online);
    const bool watched = s.clipViewer || s.replayPlays || inRace;
    const bool shown = misc::minimap::legacyShown(s.replayEditor, watched, driven);
    // A map that shows no replay 3 s after it loaded (and no race runs): once per map, what its replay chain held.
    static char s_map[32] = {};
    static DWORD s_mapTick = 0;
    static bool s_described = false;
    if (strcmp(s_map, g_legacyMapUid) != 0) {
        memcpy(s_map, g_legacyMapUid, sizeof(s_map));
        s_mapTick = GetTickCount();
        s_described = false;
    }
    if (shown) s_described = true;
    if (!s_described && s_map[0] && !legacyRunningCar() && GetTickCount() - s_mapTick > 3000) {
        s_described = true;
        char text[1024];
        legacyDescribeReplay(*g_legacy, s, text, sizeof(text));
        TMVS_LOG("engine (%s): minimap: no replay shows 3 s after the map loaded: %s", g_legacy->tag, text);
    }
    static int s_last = -1, s_lines = 0;
    // 3: a ghost of the open replay replays under a race whose car is another one (a run of mine against it).
    const int state = shown ? 1 : ((s.replayEditor || watched) && driven ? 2 : (s.race && s.replayMobil ? 3 : 0));
    if (state != s_last && s_lines < 40) {
        s_last = state;
        s_lines++;
        static const char* const kStates[] = {"no replay shows: not on screen", "a replay shows: on screen",
                                              "a replay is open but a race's car is driven: not on screen",
                                              "a ghost of the open replay replays under a race with another car: a run, not on screen"};
        const void* car = legacyRunningCar();
        TMVS_LOG("engine (%s): minimap: %s (replay editor %d, replay watched %d; race %s, the replay's car %p, the race's car %p%s, run %s)", g_legacy->tag,
                 kStates[state], s.replayEditor ? 1 : 0, watched ? 1 : 0,
                 !s.race ? "none" : s.raceKind >= 0 ? kLegacyRaces[s.raceKind].c.name : "of another class", s.replayMobil, car ? car : s.car,
                 inRace ? ": the replay under the race" : "", !s.info ? "none" : s.infoState == kLegacyStateRunning ? "running" : "not running");
    }
    return shown;
}

bool legacyReplayCarPose(CarPose& pose) {
    pose = CarPose();
    if (!g_legacy) return false;
    const LegacyState& s = g_legacyState;
    if (!s.game || !(s.replayEditor || s.clipViewer || s.replayPlays || legacyReplayInRace())) return false;
    float iso[12];
    int which = -1, ghosts = 0, reason = 0;
    DWORD carClass = 0;
    const bool found = legacyReplayCarRead(s, iso, which, ghosts, reason, carClass);
    // Each change of what was found (the ghost, the reason, the ghosts' count: a replay's ghosts may come a moment
    // after it starts), at most 30 lines.
    static int s_which = -2, s_reason = -1, s_ghosts = -1, s_lines = 0;
    if ((found ? which : -1) != s_which || reason != s_reason || ghosts != s_ghosts) {
        s_which = found ? which : -1, s_reason = reason, s_ghosts = ghosts;
        if (s_lines++ < 30) {
            static const char* const kWhy[] = {"", "no replay record", "no ghosts in the replay record", "no ghost of its class",
                                               "no ReplayMobil of the car's class", "the car's place not readable", "not readable"};
            if (found) TMVS_LOG("engine (%s): minimap: the replay's car is ghost %d of %d (its ReplayMobil)", g_legacy->tag, which, ghosts);
            else if (reason == 4) TMVS_LOG("engine (%s): minimap: no car in the replay's ghosts (%d: %s, class %08lx): the whole track", g_legacy->tag, ghosts,
                                           kWhy[reason], static_cast<unsigned long>(carClass));
            else TMVS_LOG("engine (%s): minimap: no car in the replay's ghosts (%d: %s): the whole track", g_legacy->tag, ghosts,
                          reason >= 0 && reason <= 6 ? kWhy[reason] : "?");
        }
    }
    if (!found) return false;
    memcpy(pose.position, iso + 9, sizeof(pose.position));
    // The car's axes: the location's columns (right, up, forward: the model's z is its forward, see LegacyEngine).
    float column[3][3];
    for (int c = 0; c < 3; c++) {
        float length = 0.0f;
        for (int r = 0; r < 3; r++) {
            column[c][r] = iso[r * 3 + c];
            length += column[c][r] * column[c][r];
        }
        length = sqrtf(length);
        if (!(length > 1e-3f && length < 1e3f)) return false;
        for (int r = 0; r < 3; r++) column[c][r] /= length;
    }
    memcpy(pose.right, column[0], sizeof(pose.right));
    memcpy(pose.up, column[1], sizeof(pose.up));
    memcpy(pose.forward, column[kForwardColumn], sizeof(pose.forward));
    pose.frontAxle = kFrontAxle;
    pose.rearAxle = kRearAxle;
    pose.halfTrack = kHalfTrack;
    pose.contactHeight = kContactHeight;
    pose.source = 2;
    return true;
}

namespace {
// The 2006 engine: the local player's CTrackManiaPlayerInfo (see LegacyEngine::infoStart), while its race is
// the one running (its clock moved within the last 5 s: the finish is read in that time).
bool legacyRaceTimes(RaceTimes& out) {
    const LegacyState& s = g_legacyState;
    if (!s.race || !s.info || !g_legacyClockTick || GetTickCount() - g_legacyClockTick > 5000) return false;
    __try {
        const BYTE* race = static_cast<const BYTE*>(s.race);
        const BYTE* info = static_cast<const BYTE*>(s.info);
        const bool lap = *reinterpret_cast<const DWORD*>(race + g_legacy->raceLapTimes) != 0;
        const DWORD state = *reinterpret_cast<const DWORD*>(info + g_legacy->infoState);
        const DWORD start = *reinterpret_cast<const DWORD*>(info + (lap ? g_legacy->infoLapStart : g_legacy->infoStart));
        out.finished = state == 2;
        out.started = state == 1 || state == 2;
        if (out.finished) out.time = *reinterpret_cast<const int*>(info + (lap ? g_legacy->infoLapFinalTime : g_legacy->infoFinalTime));
        else if (state == 1) out.time = static_cast<int>(*reinterpret_cast<const DWORD*>(race + g_legacy->raceClock) - start);
        out.passed = *reinterpret_cast<const int*>(info + g_legacy->infoPassed);
        const DWORD count = *reinterpret_cast<const DWORD*>(info + g_legacy->infoCheckpoints);
        const DWORD* entries = *reinterpret_cast<const DWORD* const*>(info + g_legacy->infoCheckpoints + 4);
        if (count > static_cast<DWORD>(RaceTimes::kMax) || (count && !entries)) return false;
        out.count = static_cast<int>(count);
        for (DWORD i = 0; i < count; i++) out.times[i] = static_cast<int>(entries[i * 2]);
        out.race = s.race;
        if (out.time < 0 || out.time > 24 * 3600 * 1000 || out.passed < 0 || out.passed > 100000) return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = RaceTimes();
        return false;
    }
    return true;
}
} // namespace

bool raceTimes(RaceTimes& out) {
    out = RaceTimes();
    if (g_legacy) {
        const bool ok = legacyRaceTimes(out);
        if (!ok) out = RaceTimes();
        // The first time the race's times are read on a map, for the log.
        static LONG s_logged = -1;
        if (ok && s_logged != g_mapLoads) {
            s_logged = g_mapLoads;
            TMVS_LOG("engine (%s): race times read: %d checkpoint entries, %d passed, time %d ms", g_legacy->tag, out.count, out.passed, out.time);
        }
        return ok;
    }
    // A few seconds after the race last checked its player: after the finish it soon stops, and
    // the finish's time is read in that moment (setChallengeDetour forgets the race with its map).
    if (!g_build || !g_race || !g_racePlayer || GetTickCount() - g_racePlayerTick > 5000) return false;
    __try {
        const BYTE* race = static_cast<const BYTE*>(g_race);
        const BYTE* info = *reinterpret_cast<const BYTE* const*>(static_cast<const BYTE*>(g_racePlayer) + kPlayerInfo);
        if (!info || *reinterpret_cast<void* const*>(info + kInfoPlayer) != g_racePlayer) {
            static bool s_logged = false;
            if (!s_logged) {
                s_logged = true;
                TMVS_LOG("engine: race times: the player's info (%p) doesn't point back at the player: no split times", info);
            }
            return false;
        }
        const bool lap = *reinterpret_cast<const DWORD*>(race + kRaceLapTimes) != 0;
        const DWORD start = *reinterpret_cast<const DWORD*>(info + (lap ? kInfoLapStart : kInfoStart));
        out.finished = *reinterpret_cast<const DWORD*>(info + kInfoFinished) != 0;
        out.started = start != 0 || out.finished;
        if (out.finished) out.time = *reinterpret_cast<const int*>(info + (lap ? kInfoLapFinalTime : kInfoFinalTime));
        else if (start != 0) out.time = static_cast<int>(*reinterpret_cast<const DWORD*>(race + kRaceClock) - start);
        out.passed = *reinterpret_cast<const int*>(info + kInfoPassed);
        const DWORD count = *reinterpret_cast<const DWORD*>(info + kInfoCheckpoints);
        const DWORD* entries = *reinterpret_cast<const DWORD* const*>(info + kInfoCheckpoints + 4);
        if (count > static_cast<DWORD>(RaceTimes::kMax) || (count && !entries)) return false;
        out.count = static_cast<int>(count);
        for (DWORD i = 0; i < count; i++) out.times[i] = static_cast<int>(entries[i * 2]);
        out.race = g_race;
        // Not the HUD's numbers (another build): no race as far as we know.
        if (out.time < 0 || out.time > 24 * 3600 * 1000 || out.passed < 0 || out.passed > 100000) return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = RaceTimes();
        return false;
    }
    return true;
}

bool mapOpen() {
    if (g_legacy) return g_legacyState.challenge != nullptr;
    return currentChallenge() != nullptr;
}

namespace {
// CTrackMania's current race (the field CTrackMania::SetRace writes; the same in both Forever builds: Horizon
// Host's gamectl kSpecs appRace, whose isOnline() reads it the same way).
constexpr size_t kAppRace = 0x454;
// The engine's class info (CMwClassInfo): id +0x04, parent +0x08, name +0x14. An object's MwGetClassInfo is
// `mov eax, <class info>; ret` in slot 2 of its vtable on TMNF/TMUF (slot 1 on the 2006 engine); GetMwClassId
// next to it has the same shape but returns an id, which fails the checks below.
constexpr size_t kClassInfoId = 0x04, kClassInfoParent = 0x08, kClassInfoName = 0x14;
const char* g_raceClass = "";

const char* classInfoName(const BYTE* info) {
    if (!info || !readable(info + kClassInfoName, sizeof(void*))) return nullptr;
    const char* name = *reinterpret_cast<const char* const*>(info + kClassInfoName);
    if (!name || !readable(name, 1)) return nullptr;
    for (int i = 0; i < 64; i++) {
        if (!readable(name + i, 1)) return nullptr;
        if (!name[i]) return i >= 2 && name[0] == 'C' ? name : nullptr;
    }
    return nullptr;
}

const BYTE* classInfoOf(const void* nod) {
    if (!nod || !readable(nod, sizeof(void*))) return nullptr;
    const uintptr_t* table = *static_cast<const uintptr_t* const*>(nod);
    if (!table || !readable(table, 4 * sizeof(void*))) return nullptr;
    for (int slot = 0; slot < 4; slot++) {
        const BYTE* fn = reinterpret_cast<const BYTE*>(table[slot]);
        if (!fn || !readable(fn, 6) || fn[0] != 0xb8 || fn[5] != 0xc3) continue;
        const BYTE* info = *reinterpret_cast<const BYTE* const*>(fn + 1);
        if (reinterpret_cast<uintptr_t>(info) < 0x10000 || !readable(info + kClassInfoId, sizeof(DWORD))) continue;
        const DWORD id = *reinterpret_cast<const DWORD*>(info + kClassInfoId);
        if (id && (id & 0xfff) == 0 && classInfoName(info)) return info;
    }
    return nullptr;
}

RaceKind kindOfRace(const void* race) {
    if (!race) return RaceKind::None;
    const BYTE* info = classInfoOf(race);
    const char* name = info ? classInfoName(info) : nullptr;
    if (!name) return RaceKind::Unknown;
    g_raceClass = name;
    if (strstr(name, "Net")) return RaceKind::Net;
    bool race1 = false, isRace = false;
    for (int depth = 0; info && depth < 32; depth++) {
        const char* n = classInfoName(info);
        if (!n) break;
        if (!strcmp(n, "CTrackManiaRace1P")) race1 = true;
        if (!strcmp(n, "CTrackManiaRace")) isRace = true;
        if (!readable(info + kClassInfoParent, sizeof(void*))) break;
        info = *reinterpret_cast<const BYTE* const*>(info + kClassInfoParent);
    }
    if (!isRace) return RaceKind::Unknown; // not a race at all: the field is not where expected
    return race1 ? RaceKind::Solo : RaceKind::Other;
}

// --- The video export of an endless clip (src/clipend.h) ----------------------

// The object is of this class (or, with `derived`, of one that derives from it).
bool isOfClass(const void* nod, const char* name, bool derived = false) {
    const BYTE* info = classInfoOf(nod);
    for (int depth = 0; info && depth < 32; depth++) {
        const char* n = classInfoName(info);
        if (!n) return false;
        if (!strcmp(n, name)) return true;
        if (!derived || !readable(info + kClassInfoParent, sizeof(void*))) return false;
        info = *reinterpret_cast<const BYTE* const*>(info + kClassInfoParent);
    }
    return false;
}

// A virtual function of a media block that returns a time (s). Null when it is not the game's own code.
using BlockTimeFn = float(__fastcall*)(const void*, void*);
BlockTimeFn blockTimeFn(const void* block, size_t offset) {
    const BYTE* table = *static_cast<const BYTE* const*>(block);
    if (!readable(table + offset, sizeof(void*))) return nullptr;
    BYTE* fn = *reinterpret_cast<BYTE* const*>(table + offset);
    MEMORY_BASIC_INFORMATION mbi{};
    if (!fn || !VirtualQuery(fn, &mbi, sizeof(mbi)) || mbi.AllocationBase != GetModuleHandleW(nullptr)) return nullptr;
    return reinterpret_cast<BlockTimeFn>(fn);
}

// The objects of a CFastBuffer of references. False: not such a buffer.
bool fastBuffer(const BYTE* at, DWORD most, const BYTE* const*& items, DWORD& count) {
    count = *reinterpret_cast<const DWORD*>(at);
    items = *reinterpret_cast<const BYTE* const* const*>(at + 4);
    if (!count) return true;
    return count <= most && items && readable(items, count * sizeof(void*));
}

// Adds up the clip's blocks (inside __try). False: something is not the class expected, nothing is to be changed.
bool clipBlocks(const BYTE* clip, clipend::Pick& pick) {
    if (!isOfClass(clip, "CGameCtnMediaClip") || !readable(clip, kClipStopTime + sizeof(float))) return false;
    const BYTE* const* tracks = nullptr;
    DWORD trackCount = 0;
    if (!fastBuffer(clip + kClipTracksBuffer, 4096, tracks, trackCount)) return false;
    for (DWORD t = 0; t < trackCount; t++) {
        const BYTE* track = tracks[t];
        if (!track) continue;
        if (!isOfClass(track, "CGameCtnMediaTrack") || !readable(track, kTrackBlocks + 8)) return false;
        const BYTE* const* blocks = nullptr;
        DWORD blockCount = 0;
        if (!fastBuffer(track + kTrackBlocks, 65536, blocks, blockCount)) return false;
        for (DWORD i = 0; i < blockCount; i++) {
            const BYTE* block = blocks[i];
            if (!block) continue;
            if (!isOfClass(block, "CGameCtnMediaBlock", true)) return false;
            const BlockTimeFn endGet = blockTimeFn(block, kBlockEndGet);
            if (!endGet) return false;
            clipend::Block b;
            b.end = endGet(block, nullptr);
            b.time = isOfClass(block, "CGameCtnMediaBlockTime");
            if (b.time) {
                const BlockTimeFn startGet = blockTimeFn(block, kBlockStartGet);
                if (!startGet) return false;
                b.start = startGet(block, nullptr);
            }
            pick.add(b);
        }
    }
    return true;
}

bool g_exportWithoutEnd = false; // the last export ended at once and got no end (takeExportWithoutEnd)

void exportBegan(void* self) {
    g_exportWithoutEnd = false;
    if (!g_build) return; // hooked in Nations and United Forever only
    BYTE* shooter = static_cast<BYTE*>(self);
    __try {
        if (!readable(shooter, kShooterParams + sizeof(void*))) return;
        const DWORD start = *reinterpret_cast<const DWORD*>(shooter + kShooterClipStart);
        DWORD& stop = *reinterpret_cast<DWORD*>(shooter + kShooterClipStop);
        const BYTE* viewer = *reinterpret_cast<const BYTE* const*>(shooter + kShooterViewer);
        const BYTE* clip = nullptr;
        if (isOfClass(viewer, "CGameCtnMediaClipViewer") && readable(viewer, kViewerClip + sizeof(void*)))
            clip = *reinterpret_cast<const BYTE* const*>(viewer + kViewerClip);
        if (!isOfClass(clip, "CGameCtnMediaClip") || !readable(clip, kClipStopTime + sizeof(float))) clip = nullptr;
        char raw[48] = "not found";
        if (clip) snprintf(raw, sizeof(raw), "%g s", *reinterpret_cast<const float*>(clip + kClipStopTime));
        TMVS_LOG("engine: video export: the clip runs from %lu to %lu ms (its own end: %s)", start, stop, raw);
        if (!clipend::endsAtOnce(start, stop)) return;

        // The game would end the export after one step. In the replay editor: the player's own clip, without the
        // tracks the editor adds to the copy it shoots. A replay exported from the menu has no such tracks.
        const BYTE* own = clip;
        const BYTE* tracker = static_cast<const BYTE*>(currentMediaTracker());
        if (tracker && readable(tracker, kTrackerShooter + sizeof(void*)) &&
            *reinterpret_cast<const BYTE* const*>(tracker + kTrackerShooter) == shooter)
            own = *reinterpret_cast<const BYTE* const*>(tracker + kTrackerClip);
        clipend::Pick pick;
        if (!own || !clipBlocks(own, pick)) {
            TMVS_LOG("engine: video export: the clip's end is not after its start and its tracks can't be read: left as it is");
            g_exportWithoutEnd = true;
            return;
        }
        const DWORD end = clipend::stopFor(start, stop, pick);
        if (end == stop) {
            TMVS_LOG("engine: video export: the clip has no end (%d blocks, %d of them endless, %d the editor's), so the game stops at once. "
                     "Turn off Keep playing on its tracks and press Play once, then export again",
                     pick.blocks, pick.endless, pick.helpers);
            g_exportWithoutEnd = true;
            return;
        }
        stop = end;
        TMVS_LOG("engine: video export: the clip is endless (Keep playing), the game would stop at once: it ends with its last block now, at "
                 "%lu ms (%d blocks, %d of them endless, %d the editor's)",
                 end, pick.blocks, pick.endless, pick.helpers);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        TMVS_LOG("engine: video export: the clip can't be read, its end stays as it is");
    }
}

// --- The wind after a video export ---------------------------------------------

// The wind you hear in a fast car is no sound of the car: it is one of the interface's sounds, made once at the
// game's start, a loop. UpdateListener (called by the camera update of the clip viewer or of the race) plays it
// from the camera's speed, from 75 km/h up, and is also the only one that stops it. An export of a replay from the
// menu ends with the car still driving: the viewer's camera update is gone from then on, the map closes, and the
// loop goes on in the menu until the next race moves a camera (my test 2026-12-22). The car's own sounds
// belong to the map, the audio port drops them once it is closed.
constexpr size_t kAppInterface = 0x28;          // CGameInterface*
constexpr size_t kAppAudioPort = 0x68;          // CAudioPort*
constexpr size_t kInterfaceSounds = 0xd0;       // CGameInterface: CFastArray<CAudioSound*>
constexpr DWORD kWindSound = 12;                // 13 and 14: into a tunnel, out of it
constexpr size_t kPortSounds = 0x48;            // CAudioPort: CFastBuffer<CAudioSound*>
constexpr size_t kSoundVolume = 0x3c;           // float
constexpr size_t kSoundPlug = 0x44;             // CPlugSound*
constexpr size_t kSoundStarted = 0x50;          // when it was started, 0 = stopped
constexpr size_t kSoundSize = 0x78;
constexpr size_t kPlugSoundLoop = 0x24;         // int
DWORD g_windCheckAt = 0;                        // when to log the sounds once more after an export (0 = not)

// Logs how many of the game's sounds are playing, and how many of them are loops.
void logGameSounds(const char* when) {
    __try {
        const BYTE* app = static_cast<const BYTE*>(g_app);
        if (!app || !readable(app + kAppAudioPort, sizeof(void*))) return;
        const BYTE* port = *reinterpret_cast<const BYTE* const*>(app + kAppAudioPort);
        const BYTE* const* sounds = nullptr;
        DWORD count = 0;
        if (!port || !readable(port + kPortSounds, 8) || !fastBuffer(port + kPortSounds, 4096, sounds, count)) return;
        int playing = 0, loops = 0;
        for (DWORD i = 0; i < count; i++) {
            const BYTE* sound = sounds[i];
            if (!sound || !readable(sound, kSoundSize) || !*reinterpret_cast<const DWORD*>(sound + kSoundStarted)) continue;
            playing++;
            const BYTE* plug = *reinterpret_cast<const BYTE* const*>(sound + kSoundPlug);
            if (plug && readable(plug + kPlugSoundLoop, sizeof(int)) && *reinterpret_cast<const int*>(plug + kPlugSoundLoop)) loops++;
        }
        TMVS_LOG("engine: %s: %d of the game's %lu sounds playing, %d of them loops", when, playing, count, loops);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void stopExportWind() {
    if (!g_build || !g_app) return; // Nations and United Forever only
    logGameSounds("video export: at its end");
    __try {
        const BYTE* app = static_cast<const BYTE*>(g_app);
        if (!readable(app + kAppInterface, sizeof(void*))) return;
        const BYTE* ui = *reinterpret_cast<const BYTE* const*>(app + kAppInterface);
        const BYTE* const* sounds = nullptr;
        DWORD count = 0;
        if (!isOfClass(ui, "CGameInterface", true) || !readable(ui + kInterfaceSounds, 8) ||
            !fastBuffer(ui + kInterfaceSounds, 256, sounds, count) || count <= kWindSound)
            return;
        BYTE* wind = const_cast<BYTE*>(sounds[kWindSound]);
        if (!isOfClass(wind, "CAudioSound", true) || !readable(wind, kSoundSize)) return;
        // push esi / mov esi, ecx / cmp [esi + 50h], 0 / je +0eh / mov ecx, [esi + 74h]
        static const BYTE kStop[] = {0x56, 0x8b, 0xf1, 0x83, 0x7e, 0x50, 0x00, 0x74, 0x0e, 0x8b, 0x4e, 0x74};
        const void* stop = reinterpret_cast<const void*>(rebase(g_build->audioSoundStop));
        if (!readable(stop, sizeof(kStop)) || memcmp(stop, kStop, sizeof(kStop))) return;
        float& volume = *reinterpret_cast<float*>(wind + kSoundVolume);
        const bool playing = *reinterpret_cast<const DWORD*>(wind + kSoundStarted) != 0;
        TMVS_LOG("engine: video export: the game's wind sound was %s (volume %.2f)%s", playing ? "still playing" : "silent", volume,
                 playing ? ", stopped" : "");
        if (playing) reinterpret_cast<void(__fastcall*)(void*, void*)>(rebase(g_build->audioSoundStop))(wind, nullptr);
        volume = 0.0f; // as with a camera at rest: UpdateListener fades from here, the next race starts silent
        g_windCheckAt = GetTickCount() + 2000;
        if (!g_windCheckAt) g_windCheckAt = 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        TMVS_LOG("engine: video export: the game's wind sound can't be read");
    }
}

void exportSoundsTick() {
    if (!g_windCheckAt || static_cast<int>(GetTickCount() - g_windCheckAt) < 0) return;
    g_windCheckAt = 0;
    logGameSounds("video export: 2 s later");
}
} // namespace

RaceKind raceKind() {
    if (g_legacy) {
        // The 2006 engine: the race classes are known by id (kLegacyRaces, read with the race every frame).
        const LegacyState& s = g_legacyState;
        if (s.raceKind >= 0) {
            g_raceClass = kLegacyRaces[s.raceKind].c.name;
            if (strstr(g_raceClass, "Net")) return RaceKind::Net;
            return kLegacyRaces[s.raceKind].solo ? RaceKind::Solo : RaceKind::Other;
        }
        return s.otherRace ? RaceKind::Unknown : RaceKind::None;
    }
    if (!g_build || !g_app) return RaceKind::None;
    // The class walk runs only when the race object or its class (vtable) changes: photo mode asks every
    // frame, and the walk is dozens of memory checks.
    static const void* s_race = nullptr;
    static uintptr_t s_vtable = 0;
    static RaceKind s_kind = RaceKind::None;
    static const char* s_class = "";
    __try {
        const BYTE* app = static_cast<const BYTE*>(g_app);
        if (!readable(app + kAppRace, sizeof(void*))) return RaceKind::Unknown;
        void* race = *reinterpret_cast<void* const*>(app + kAppRace);
        if (!race) {
            s_race = nullptr;
            return RaceKind::None;
        }
        if (!readable(race, sizeof(void*))) return RaceKind::Unknown;
        const uintptr_t table = *static_cast<const uintptr_t*>(race);
        if (race == s_race && table == s_vtable) {
            g_raceClass = s_class;
            return s_kind;
        }
        const RaceKind kind = kindOfRace(race);
        if (kind == RaceKind::Unknown) return kind; // not readable this time: asked again next frame
        s_race = race;
        s_vtable = table;
        s_kind = kind;
        s_class = g_raceClass;
        return kind;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return RaceKind::Unknown;
    }
}

const char* raceClassName() {
    return g_raceClass;
}

bool currentMapComments(std::string& comments) {
    static wchar_t text[16384];
    void* challenge = currentChallenge();
    if (!challenge || !commentsInMemory(challenge, text, 16384)) return false;
    comments = toUtf8(text, static_cast<int>(wcslen(text)));
    return true;
}

bool setCurrentMapComments(const std::string& comments) {
    void* challenge = currentChallenge();
    if (!challenge || !g_setChallenge) return false;
    const int n = MultiByteToWideChar(CP_UTF8, 0, comments.c_str(), static_cast<int>(comments.size()), nullptr, 0);
    std::wstring wide(n > 0 ? n : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, comments.c_str(), static_cast<int>(comments.size()), &wide[0], n);
    if (!writeComments(challenge, wide.c_str(), static_cast<uint32_t>(wide.size()))) return false;
    TMVS_LOG("engine: comments of the open map set (%u characters)", static_cast<unsigned>(wide.size()));
    return true;
}

int raceResets() {
    return static_cast<int>(g_raceResets);
}

int respawns() {
    return static_cast<int>(g_respawns);
}

int blocksRemoved() {
    // The hook's count, plus the removals the block array's count showed (when RemoveBlock isn't hooked).
    return static_cast<int>(g_blocksRemoved) + blockorder::countDrops();
}

void setProjectionJitter(float x, float y) {
    g_jitter[0] = x;
    g_jitter[1] = y;
}

void setProjectionTile(float scaleX, float scaleY, float offsetX, float offsetY) {
    g_tile[0] = scaleX;
    g_tile[1] = scaleY;
    g_tile[2] = offsetX;
    g_tile[3] = offsetY;
}

void setMainCamera(const void* camera) {
    g_mainCamera = camera;
    if (g_legacy && g_legacyOutsideProjection && g_legacyOutsideProjection != g_legacyMainProjection) {
        g_legacyMainProjection = g_legacyOutsideProjection;
        static int s_logged = 0;
        if (s_logged++ < 4) TMVS_LOG("engine (%s): the main camera's projection is computed before its begin (struct %p)", g_legacy->tag, g_legacyMainProjection);
    }
}

bool legacy() {
    return g_legacy != nullptr;
}

bool eswc() {
    return g_legacy && g_legacy->game == legacy::Game::Eswc;
}

int legacyGame() {
    return g_legacy ? static_cast<int>(g_legacy->game) : -1;
}

LegacyFeatures legacyFeatures() {
    LegacyFeatures f;
    if (!g_legacy) return f;
    f.blockDetail = legacyBlockDetailFound();
    f.grassReach = legacyGrassReachFound();
    f.viewDistance = g_zclip != nullptr && g_zclipLayout == &kLegacyZClip;
    f.gameFx = g_fxCanActive[1] != nullptr;
    f.freeCam = g_freeCamSet != nullptr;
    return f;
}

const char* legacyName() {
    return g_legacy && g_legacyExe ? g_legacyExe->name : "";
}

const char* gameName() {
    if (g_legacy && g_legacyExe) return g_legacyExe->name;
    return g_build ? g_build->name : "";
}

bool exeRefused(const char** why) {
    if (why) *why = g_legacyRefusal;
    return g_legacyRefused;
}

bool legacyCarPosition(float position[3]) {
    if (!g_legacy || !g_legacyState.car) return false;
    __try {
        const float* iso = legacyLocationHeld(g_legacyState.car);
        if (!iso) return false;
        memcpy(position, iso + 9, 3 * sizeof(float));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

const wchar_t* legacyLogName() {
    wchar_t path[MAX_PATH] = {};
    if (!GetModuleFileNameW(nullptr, path, MAX_PATH)) return nullptr;
    const legacy::Exe* exe = legacy::byFileName(path);
    return exe ? exe->logName : nullptr;
}

void setLensOffset(float x, float y, float focusDistance) {
    const float xy[2] = {x, y};
    setLensSamples(x == 0.0f && y == 0.0f ? nullptr : xy, 1, focusDistance);
}

void setLensSamples(const float* xy, int count, float focusDistance) {
    if (!xy || count <= 0 || !(focusDistance > 0.0f) || !std::isfinite(focusDistance)) {
        if (g_lensCount > 0) TMVS_LOG("engine: lens offsets off");
        g_lensCount = 0;
        g_loggedLens = false;
        g_lensUsed = -1;
        return;
    }
    count = (std::min)(count, kMaxLensSamples);
    for (int i = 0; i < count; i++) {
        const bool ok = std::isfinite(xy[2 * i]) && std::isfinite(xy[2 * i + 1]);
        g_lensXY[i][0] = ok ? xy[2 * i] : 0.0f;
        g_lensXY[i][1] = ok ? xy[2 * i + 1] : 0.0f;
    }
    g_lensCount = count;
    // Nearer than about the near plane the shear would throw the image about.
    g_lensFocus = (std::max)(focusDistance, 0.05f);
    g_lensRenders = 0;
}

bool mainCameraSample(int& index, int& count, int& lensEntry) {
    index = g_gameSample[0];
    count = g_gameSample[1];
    lensEntry = g_lensUsed;
    return index >= 0;
}

bool cameraMatrices(float view[16], float projection[16]) {
    if (!g_beginMatrices) return false;
    memcpy(view, &g_beginView, sizeof(g_beginView));
    memcpy(projection, &g_beginProjection, sizeof(g_beginProjection));
    return true;
}

void setProjectionZoom(float zoom) {
    g_zoom = zoom < 1.0f ? 1.0f : zoom;
}

bool hidingCars() {
    // The 2006 engine hides its cars in the game itself (legacyHideCars): no draw is skipped at the device.
    return g_hideCars && !g_legacy;
}

bool carDrawNow() {
    return g_carDrawNow;
}

// The car's shadow. A hidden car's shadow is not a draw of its mesh (the log of a hidden car showed no
// such draw): the game gives an item a shadow texture count (CHmsItem +0x18, low byte, with bit 23) and a
// fake shadow (bit 27), and CTrackMania::VehicleSetVisibility takes both away from the car it hides with
// the item's own setters. The same setters on the cars' items (the ones their colour draws came from),
// the words kept and put back with them; looked at every frame while hiding, since the game sets them
// again when it shows a car (a camera change). The items go with the map: nothing is called on them after.
std::unordered_map<uintptr_t, uint32_t> g_shadowSaved;
LONG g_shadowSavedMap = -1, g_shadowSavedCloses = -1;
constexpr size_t kItemShadowWord = 0x18;
using ItemShadowTexFn = void(__fastcall*)(void*, void*, unsigned char, int);
using ItemShadowFakeFn = void(__fastcall*)(void*, void*, int);

void carShadowsSet(uintptr_t item, uint32_t word) {
    __try {
        reinterpret_cast<ItemShadowTexFn>(rebase(g_build->itemSetShadowTex))(reinterpret_cast<void*>(item), nullptr, static_cast<unsigned char>(word & 0xff), (word >> 23) & 1);
        reinterpret_cast<ItemShadowFakeFn>(rebase(g_build->itemSetShadowFake))(reinterpret_cast<void*>(item), nullptr, (word >> 27) & 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void carShadows(bool hide) {
    if (!g_build) return;
    const bool gone = g_shadowSavedMap != g_mapLoads || g_shadowSavedCloses != g_mapCloses;
    if (gone) {
        g_shadowSaved.clear(); // the items were freed with their map: not touched
        g_shadowSavedMap = g_mapLoads;
        g_shadowSavedCloses = g_mapCloses;
    }
    if (!hide) {
        for (const auto& kept : g_shadowSaved) carShadowsSet(kept.first, kept.second);
        if (!g_shadowSaved.empty()) TMVS_LOG("engine: hide car: the cars' shadows back (%u item(s))", static_cast<unsigned>(g_shadowSaved.size()));
        g_shadowSaved.clear();
        return;
    }
    if (g_vehicleItemsMap != g_mapLoads) return; // none learned on this map yet
    for (const uintptr_t item : g_vehicleItems) {
        uint32_t word = 0;
        __try {
            word = *reinterpret_cast<const uint32_t*>(item + kItemShadowWord);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            continue;
        }
        if (!(word & 0xff) && !((word >> 23) & 1) && !((word >> 27) & 1)) continue; // no shadow now
        g_shadowSaved.emplace(item, word); // the first word seen is the game's (not ours, which has none)
        carShadowsSet(item, word & ~0x88000ffu);
        static int s_lines = 0;
        if (s_lines < 10) {
            s_lines++;
            TMVS_LOG("engine: hide car: shadow of item %p switched off (shadow textures %u, flag %u, fake shadow %u)", reinterpret_cast<void*>(item), word & 0xff,
                     (word >> 23) & 1, (word >> 27) & 1);
        }
    }
}

void hideCars(bool hide) {
    if (hide != g_hideCars) TMVS_LOG("engine: the cars' draws %s", hide ? "skipped (photo mode)" : "back");
    g_hideCars = hide;
    if (g_legacy) return; // applied once a frame by legacyPoll (the game's thread)
    carShadows(hide);
}

void hideEditor(bool hide) {
    if (hide != g_hideEditor) {
        g_hideEditor = hide;
        applyEditorVisibility();
        return;
    }
    // Every frame while hidden: an editor opened (or replaced) since is hidden too.
    if (hide && g_mediaInterface) {
        void* tracker = currentMediaTracker();
        if (tracker && tracker != g_mediaApplied) applyEditorVisibility();
    }
}

bool replayEditorOpen() {
    if (g_legacy) return g_legacyState.replayEditor; // read once a frame (legacyPoll)
    return currentMediaTracker() != nullptr;
}

bool editorOpen() {
    if (g_legacy) return g_legacyState.editor != 0;
    if (!g_build || !g_app) return true; // not readable: as if one were open (no watched replay then)
    __try {
        const BYTE* app = static_cast<const BYTE*>(g_app);
        if (!readable(app + kAppEditorPointer, sizeof(void*))) return true;
        return *reinterpret_cast<void* const*>(app + kAppEditorPointer) != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true;
    }
}

void hideOverlay(bool hide) {
    if (hide == g_hideOverlay) return;
    g_hideOverlay = hide;
    applyInterfaceVisibility();
}

void swallowEscape() {
    g_swallowEscape = true;
}

bool escapeSwallowed() {
    return g_swallowEscape;
}

void blockGameKeyboard(bool ours) {
    if (ours != g_blockKeyboard) {
        static int s_lines = 0;
        if (s_lines < 20) {
            s_lines++;
            TMVS_LOG("keys: the game's keyboard %s (a text field of the menu %s)", ours ? "held back" : "back", ours ? "has the keys" : "let go");
        }
    }
    g_blockKeyboard = ours;
}

void hostTyping() {
    const DWORD now = GetTickCount();
    g_hostTypingAt = now ? now : 1;
}

void hideGameSky(bool hide) {
    g_hideGameSky = hide;
}

void hideGameClouds(bool hide) {
    g_hideGameClouds = hide;
}

void hideSunFlare(bool hide) {
    g_hideSunFlare = hide;
}

void shaderCensus(bool on) {
    g_shaderCensus = on;
}

void legacyCensus(bool on) {
    g_legacyCensusWanted = on;
}

void legacyMaterials(bool on) {
    g_legacyMaterialsWanted = on && g_legacy;
}

void legacyDrawHooks(bool on) {
    g_legacyDrawsWanted = on && g_legacy;
}

void legacyWetDirtRoads(bool on) {
    g_legacyWetDirtRoads = on;
}

bool legacyMaterialsActive() {
    return g_legacy && g_legacyMaterialsWanted && (g_legacyDraw || g_legacyShade);
}

const void* currentShader() {
    return g_currentShader;
}

uintptr_t currentItem() {
    return g_currentItem;
}

bool isVehicleDraw() {
    return isVehicle(g_currentShader);
}

Material currentMaterial() {
    return materialOf(g_currentShader);
}

Material materialClass(const void* shader) {
    return materialOf(shader);
}

bool selfLitDecal(const void* shader) {
    return selfLitOf(shader);
}

bool currentSelfLit() {
    return selfLitOf(g_currentShader);
}

bool currentSceneryGlass() {
    return sceneryGlassOf(g_currentShader);
}

bool legacyCarDraw() {
    return g_legacy && g_legacyMaterialsWanted && legacyClassOf(g_currentShader) == legacymaterials::LegacyClass::Car;
}

bool legacyGrassDraw() {
    return g_legacy && g_legacyMaterialsWanted && legacyClassOf(g_currentShader) == legacymaterials::LegacyClass::Grass;
}

bool materialFile(const void* shader, wchar_t* out, size_t size) {
    if (g_legacy) return shader && size > 0 && legacyMaterialFile(shader, out, size);
    return shader && nodFilePath(shader, out, size);
}

bool materialTextures(const void* shader, wchar_t* out, size_t size) {
    if (g_legacy) return shader && size > 0 && legacyMaterialTextures(shader, out, size);
    return shader && size > 0 && textureFiles(shader, out, size);
}

namespace {
// The shader's file name, lower case (no folders).
std::wstring legacyShaderName(const void* shader) {
    wchar_t file[160] = {};
    if (!legacyMaterialFile(shader, file, 160)) return std::wstring();
    const wchar_t* name = wcsrchr(file, L'\\');
    std::wstring out = name ? name + 1 : file;
    for (wchar_t& c : out) c = static_cast<wchar_t>(towlower(c));
    return out;
}
} // namespace

MinimapLook minimapLook(const void* shader) {
    MinimapLook look;
    if (!shader) return look;
    if (!g_legacy) {
        const Material m = materialClass(shader);
        look.ground = m == Material::Grass ? MinimapLook::Grass : m == Material::Dirt ? MinimapLook::Dirt : m == Material::Water ? MinimapLook::Water
                                                                                                                                  : MinimapLook::None;
        return look;
    }
    // Once per material and map (the minimap reads a few thousand meshes of a few dozen materials).
    static std::unordered_map<const void*, MinimapLook> s_known;
    static LONG s_loads = -1;
    if (s_loads != g_mapLoads) {
        s_loads = g_mapLoads;
        s_known.clear();
    }
    if (const auto it = s_known.find(shader); it != s_known.end()) return it->second;
    const std::wstring name = legacyShaderName(shader);
    // ESWC's shader names list their stages: "PDiff PDiff PA TOcc PX2 Grass PC3" (two projected colour maps
    // blended by alpha), "TDiff_Spec_Nrm TOcc ..." (the road: the mesh's texture coordinates), "VDep Fence" (the
    // grass blades). My ESWC test 2026-12-09: the grass came out white with StadiumGrass1 sampled at the mesh's
    // coordinates, and grey where no colour map was found (Grass2).
    const legacymaterials::ShaderNameLook byName = legacymaterials::shaderNameLook(name);
    look.projected = byName.projected;
    look.cutout = byName.cutout;
    const legacymaterials::Match m = legacyClassifyShader(shader);
    look.className = legacymaterials::className(m.cls);
    switch (m.cls) {
    case legacymaterials::LegacyClass::Grass: look.ground = MinimapLook::Grass; break;
    case legacymaterials::LegacyClass::Dirt:
    case legacymaterials::LegacyClass::DirtRoad: look.ground = MinimapLook::Dirt; break;
    case legacymaterials::LegacyClass::Sand: look.ground = MinimapLook::Sand; break;
    case legacymaterials::LegacyClass::Snow: look.ground = MinimapLook::Snow; break;
    case legacymaterials::LegacyClass::Rock: look.ground = MinimapLook::Rock; break;
    case legacymaterials::LegacyClass::Water: look.ground = MinimapLook::Water; break;
    default:
        // Not in the table (or not readable as the table reads it): its name says grass ("... Grass2 PC3").
        if (byName.grass) {
            look.ground = MinimapLook::Grass;
            look.className = "Grass (by its name)";
        }
        break;
    }
    return s_known.emplace(shader, look).first->second;
}

IDirect3DBaseTexture9* materialDiffuse(const void* shader, wchar_t* file, size_t size) {
    if (file && size) file[0] = L'\0';
    if (!shader) return nullptr;
    const void* bitmap = g_legacy ? legacyDiffuseBitmap(shader, file, size) : diffuseBitmap(shader, file, size);
    if (!bitmap) return nullptr;
    __try {
        const BYTE* keeper = *reinterpret_cast<const BYTE* const*>(static_cast<const BYTE*>(bitmap) + kBitmapKeeper);
        return keeper ? *reinterpret_cast<IDirect3DBaseTexture9* const*>(keeper + kKeeperTexture) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// A bitmap's keeper texture slot (materialTextureSlot); null without a keeper or with a system-memory copy.
static IDirect3DBaseTexture9** keeperTextureSlot(const void* bitmap) {
    __try {
        BYTE* keeper = *reinterpret_cast<BYTE* const*>(static_cast<const BYTE*>(bitmap) + kBitmapKeeper);
        if (!keeper || *reinterpret_cast<void* const*>(keeper + 0x8)) return nullptr;
        return reinterpret_cast<IDirect3DBaseTexture9**>(keeper + kKeeperTexture);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

IDirect3DBaseTexture9** materialTextureSlot(const void* shader, const wchar_t* name) {
    if (g_legacy || !shader || !name || !*name) return nullptr;
    wchar_t wanted[128] = {};
    wcsncpy_s(wanted, name, _TRUNCATE);
    _wcslwr_s(wanted);
    const void* bitmaps[16] = {};
    const int n = shaderBitmaps(shader, bitmaps, 16);
    for (int i = 0; i < n; i++) {
        wchar_t path[512] = {};
        if (!nodFilePath(bitmaps[i], path, 512)) continue;
        _wcslwr_s(path);
        if (wcsstr(path, wanted)) return keeperTextureSlot(bitmaps[i]);
    }
    return nullptr;
}

bool neonMaterialsKnown() {
    return g_drawShader && g_drawPass && g_textureNames;
}

void viewDistanceLimit(float metres) {
    g_viewDistance = metres > 0.0f ? metres : 0.0f;
}

void fullViewDistance(bool full) {
    g_fullViewDistance = full;
}

// BlockDetail. A block's visual is a CPlugTreeVisualMip: mesh levels from smooth to coarse, each up to a
// far distance (SetLevelFarZ). Which one is drawn: CPlugTreeVisualMip::SetQualityFromMinZ (TMNF 0x00551dd0,
// TMUF 0x00551c60) takes the block's distance times the global float CPlugTreeVisualMip::s_ScaleZ and picks
// the level from that (0 or below the first level's start: the smooth level). Both callers go through it:
// the tree's own RenderBefore (0x0086b110) and the packed static blocks, CHmsZoneVPacker::CellAreAllMipLow
// (0x00551eb0: a whole cell drawn coarse when every tree in it is at its last level, also from the
// distance times s_ScaleZ). s_ScaleZ is 1.0; CHmsViewport::ApplySystemConfig (0x0052ddc0) sets it from the
// display config's GeomLodScaleZ (CSystemConfigDisplay +0x84, 1.0; 4.0 on GeForce 6100 / C51, Tweak_NVidia_C51)
// and logs "[Hms] CPlugTreeVisualMip::s_ScaleZ = "; the viewport's TargetFps (off by default, CHmsViewport::Run)
// would adapt it between 0.001 and 1. Its other readers: the viewport's MipScaleZ parameter and the bench's
// result file. Nothing in the physics: drawing only. Smaller is finer: 0.25 draws the smooth levels to 4x the
// distance, 0 always the smooth one.
namespace {
constexpr uintptr_t kMipScaleZ[] = {0x00d12c14, 0x00d14c84};     // per kBuilds entry: TMNF, TMUF
constexpr uintptr_t kMipScaleZRead[] = {0x00551de1, 0x00551c71}; // SetQualityFromMinZ: fld dword ptr [s_ScaleZ]
static_assert(sizeof(kMipScaleZ) / sizeof(kMipScaleZ[0]) == sizeof(kBuilds) / sizeof(kBuilds[0]), "one s_ScaleZ per build");
constexpr size_t kDisplayGeomLodScaleZ = 0x84;
float* g_mipScaleZ = nullptr;
bool g_mipScaleZTried = false;
int g_blockDetailLevel = 0;      // the level applied (0: the game's value untouched)
float g_blockDetailWritten = 0.0f;
unsigned g_blockDetailRewrites = 0;

// The display config's GeomLodScaleZ (what ApplySystemConfig gives s_ScaleZ); 1 when not readable.
float gameGeomLodScaleZ() {
    __try {
        const BYTE* config = *reinterpret_cast<const BYTE* const*>(rebase(g_build->systemConfig));
        if (!config) return 1.0f;
        const BYTE* display = *reinterpret_cast<const BYTE* const*>(config + (*reinterpret_cast<const int*>(config + 0x20) ? 0x28 : 0x24));
        if (!display) return 1.0f;
        const float value = *reinterpret_cast<const float*>(display + kDisplayGeomLodScaleZ);
        return std::isfinite(value) && value > 0.0f && value <= 16.0f ? value : 1.0f;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 1.0f;
    }
}

// Roads further: at 1.5x, 2x and 4x the road blocks keep their smooth mesh to twice that (3x, 4x, 8x), the
// rest of the map stays at the step. s_ScaleZ is global, so the road trees' distance is halved on its way
// into SetQualityFromMinZ: both of its calls are pointed at roadQualityDetour (CellAreAllMipLow TMNF
// 0x00551fe9 / TMUF 0x00551e79, RenderBefore 0x0086b187 / 0x0086b8c7).
// A road tree: a CPlugTreeVisualMip whose first (smooth) level has a material whose colour map's file names
// a road ("StadiumRoadD", "StadiumRoadBorderD", "StadiumLoopRoad...", the other environments' "...Road...").
// The levels: CPlugTreeVisualMip +0xac, a CFastBuffer of CPlugTree* (count, data; GetChildToRenderMip);
// a CPlugTree's children +0x28 (GetChild), its shader +0x94 (SetShader). One look per tree and map.
// The packed cells: CHmsZoneVPacker::CellAreAllMipLow draws a whole cell coarse without asking its trees
// when the cell's distance (times s_ScaleZ) reaches the cell's own threshold (CHmsVPackerCell +0x48), so for
// a cell with a road tree (its trees: +0x4c, CFastBuffer of 32-byte STreeMipLocated, the mip at +4) that
// threshold is doubled for the call (its caller CellCullAndRenderObjects TMNF 0x00552147 / TMUF 0x00551fd7
// pointed at roadCellDetour) and put back after it: the cell asks its trees, the road ones answer smooth.
constexpr uintptr_t kRoadQualityCalls[][2] = {{0x00551fe9, 0x0086b187}, {0x00551e79, 0x0086b8c7}};
constexpr uintptr_t kSetQualityFromMinZ[] = {0x00551dd0, 0x00551c60};
constexpr uintptr_t kRoadCellCall[] = {0x00552147, 0x00551fd7};
constexpr uintptr_t kCellAreAllMipLow[] = {0x00551eb0, 0x00551d40};
constexpr size_t kMipLevels = 0xac;
constexpr size_t kTreeChildren = 0x28;
constexpr size_t kTreeShader = 0x94;
constexpr size_t kCellThreshold = 0x48;
constexpr size_t kCellTrees = 0x4c;
constexpr float kRoadFactor = 0.5f; // roads: twice the step's distance

// GrassReach. Stadium's detail grass (the blades around the camera: "VDep Fence" with StadiumGrassFenceD,
// engine.cpp detailGrassMaterial) is the first level of a CPlugTreeVisualMip whose next level is nothing.
// Two things end it, both from the mip's far distances (LevelsFarZ, TMNF +0xb4 {count, data}): the level
// choice (SetQualityFromMinZ: the distance times s_ScaleZ against the lookup SetDistributionFromFarZs
// builds from LevelsFarZ) and the fence shader, which collapses every blade beyond the level's far distance
// (its constant TreeMip_MinMaxZ, case 0xac of CDx9ShaderKeeper::GPU_LoadCstFloats 0x009bd965: LevelsFarZ of
// the current level over the camera's zoom, without s_ScaleZ: why Block detail never moved the grass's
// edge). The fade towards the edge (TransTreeMip, 1 - distance / LevelsFarZ[0]) reads the same values.
// So the mod multiplies the grass mips' LevelsFarZ (src/grassreach.h) and calls the game's
// SetDistributionFromFarZs (TMNF 0x0086b1b0, TMUF 0x0086b8f0; what SetLevelFarZ, AddLevel and the mip's
// Chunk call after changing them). The mips are seen in the mesh level hooks below before their level is
// picked; the packed cells' threshold (the largest last-but-one far distance of their trees, from when they
// were packed: CHmsVPackerCell::AddTreeMip 0x005570f0) is raised by the reach for a cell with grass, as for
// the road cells. Drawing only: nothing of the physics reads a mip.
// Forever's CPlugModelFences (class 0x090a4000, LodDist +0x4c) has no builder left (CPlugMaterialFxFur::AddFences
// 0x008c7da0 returns at once): its grass comes prebuilt in the block meshes, the same VDep Fence trees.
// The 2006 engine (Nations ESWC 0.1.7.9): its grass is built at load from CPlugModelFences (class 0x090a4000;
// BlockSizeXZ +0x18, BlockFenceCountXZ +0x1c, RandSeed +0x40, LodDist +0x44) by 0x00539cb0 (called at 0x00588c07
// from the models loop 0x00588b30): a CPlugModelLodMesh (class 0x0909c000, ctor 0x0053ebf0) with two levels
// (SetLevelCount 0x0053f6c0), the first's far distance LodDist (0x0053f970), the second empty; drawn as the
// same CPlugTreeVisualMip (levels {+0xb0, +0xb4}, far distances {+0xbc, +0xc0}, the level +0xc4, the scaled
// distance +0xc8). Its TreeMip_MinMaxZ (constant 165, 0x0083e3fc) reads the far distances the same way, the
// fade (0x00809603) +0xc8 over the first far distance. LegacyEngine::grass. Sunrise and Original have no
// CPlugModelFences (their grass is CPlugTreeGrass, class 0x0903d000, and CPlugMaterialFxFur's fences): nothing there.
constexpr uintptr_t kSetDistribution[] = {0x0086b1b0, 0x0086b8f0};
constexpr unsigned char kSetDistributionStart[] = {0x83, 0xec, 0x18, 0x55, 0x56, 0x8b, 0xf1, 0x57, 0x8d, 0x8e, 0xac, 0x00, 0x00, 0x00};
constexpr size_t kMipFarZ = 0xb4;

using SetQualityFn = unsigned(__fastcall*)(void*, void*, float);
using CellMipLowFn = int(__fastcall*)(void*, void*, void*);
using SetDistributionFn = void(__fastcall*)(void*, void*);
using LegacyCellFn = uintptr_t(__fastcall*)(void*, void*, void*, uintptr_t);
using LegacyRenderBeforeFn = void(__fastcall*)(void*, void*, void*, void*, void*, void*, void*, uintptr_t);
SetQualityFn g_setQuality = nullptr;
CellMipLowFn g_cellMipLow = nullptr;
SetDistributionFn g_setDistribution = nullptr;
LegacyCellFn g_legacyCell = nullptr;
LegacyRenderBeforeFn g_legacyRenderBefore = nullptr;
bool g_roadHooksTried = false;
bool g_mipHooksIn = false;
float g_roadFactor = 1.0f; // times the road trees' distance (1: off)
float g_grassReach = 1.0f; // times the grass mips' far distances (1: the game's)
bool g_grassSeen = false;  // GrassReach was above Game once: the mips are looked at (also to put the game's back)
struct TreeKind {
    bool road;
    bool grass;
};
std::unordered_map<const void*, TreeKind> g_roadTrees;
struct RoadCell {
    unsigned trees;
    bool road;
    bool grass;
};
std::unordered_map<const void*, RoadCell> g_roadCells;
LONG g_roadMap = -1;
unsigned g_roadTreesFound = 0;
std::unordered_map<const void*, grassreach::Mip> g_grassMips; // kept over maps (the mips live with their blocks)
unsigned g_grassWrites = 0, g_grassRefused = 0;

size_t mipLevelsAt() { return g_legacy ? g_legacy->grass.mipLevels : kMipLevels; }
size_t mipFarZAt() { return g_legacy ? g_legacy->grass.mipFarZ : kMipFarZ; }

// The shaders of a mip's first level and its subtree (at most `max`, 64 trees looked at).
int mipShaders(const void* mip, const void** out, int max) {
    int n = 0;
    const size_t levelsAt = mipLevelsAt(), shaderAt = g_legacy ? g_legacy->treeShader : kTreeShader;
    __try {
        const BYTE* m = static_cast<const BYTE*>(mip);
        const uint32_t levels = *reinterpret_cast<const uint32_t*>(m + levelsAt);
        const void* const* level = *reinterpret_cast<const void* const* const*>(m + levelsAt + 4);
        if (!levels || levels > 32 || !level) return 0;
        const void* stack[32] = {level[0]};
        int top = 1, visited = 0;
        while (top > 0 && visited < 64) {
            const BYTE* tree = static_cast<const BYTE*>(stack[--top]);
            visited++;
            if (!tree) continue;
            const void* shader = *reinterpret_cast<const void* const*>(tree + shaderAt);
            if (shader && n < max) out[n++] = shader;
            const uint32_t count = *reinterpret_cast<const uint32_t*>(tree + kTreeChildren);
            const void* const* children = *reinterpret_cast<const void* const* const*>(tree + kTreeChildren + 4);
            if (count > 256 || (count && !children)) continue;
            for (uint32_t i = 0; i < count && top < 32; i++) stack[top++] = children[i];
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return n;
}

void roadForgetOtherMap() {
    if (g_roadMap == g_mapLoads) return;
    g_roadTrees.clear();
    g_roadCells.clear();
    g_roadMap = g_mapLoads;
}

// The 2006 engine's detail grass: a material with the fence grass texture (ESWC's StadiumGrassFence:
// RenderGrassVDep, StadiumGrassFenceD, FenceShadeXZ). Its textures through the census reader.
bool legacyGrassShader(const void* shader) {
    static std::unordered_map<const void*, bool> s_known;
    static LONG s_map = -1;
    if (s_map != g_mapLoads) {
        s_known.clear();
        s_map = g_mapLoads;
    }
    const auto known = s_known.find(shader);
    if (known != s_known.end()) return known->second;
    static LegacyCensusEntry c; // 5 KB, the render thread only
    bool grass = false;
    if (legacyCensusRead(shader, nullptr, c)) {
        for (int i = 0; i < c.textures && i < LegacyCensusEntry::kTextures && !grass; i++) {
            wchar_t name[128];
            wcsncpy_s(name, c.texture[i], _TRUNCATE);
            for (wchar_t* ch = name; *ch; ch++) *ch = static_cast<wchar_t>(towlower(*ch));
            grass = wcsstr(name, L"grassfence") != nullptr;
        }
    }
    if (s_known.size() < 65536) s_known.emplace(shader, grass);
    return grass;
}

// What a mip's first level draws: road (a colour map naming a road; Forever) and the detail grass (a colour
// map naming the fence grass, StadiumGrassFenceD). One look per mip and map.
TreeKind treeKind(const void* mip) {
    roadForgetOtherMap();
    const auto known = g_roadTrees.find(mip);
    if (known != g_roadTrees.end()) return known->second;
    const void* shaders[16] = {};
    const int n = mipShaders(mip, shaders, 16);
    TreeKind kind{false, false};
    wchar_t name[96] = {}, road[96] = {};
    for (int i = 0; i < n; i++) {
        if (g_legacy) {
            kind.grass = kind.grass || legacyGrassShader(shaders[i]);
            continue;
        }
        if (!kind.grass) {
            // the grass's own test (its material file "VDep Fence...", a texture StadiumGrassFence...)
            wchar_t path[512] = {};
            kind.grass = nodFilePath(shaders[i], path, 512) && detailGrassMaterial(path, shaders[i]);
        }
        name[0] = L'\0';
        if (kind.road || !diffuseBitmap(shaders[i], name, 96)) continue;
        for (wchar_t* c = name; *c; c++) *c = static_cast<wchar_t>(towlower(*c));
        if (wcsstr(name, L"road")) {
            kind.road = true;
            wcscpy_s(road, name);
        }
    }
    if (g_roadTrees.size() < 65536) g_roadTrees.emplace(mip, kind);
    if (kind.road && ++g_roadTreesFound <= 3) TMVS_LOG("engine: block detail: road tree %p (%ls), its smooth mesh twice as far", mip, road);
    return kind;
}

bool roadTree(const void* mip) {
    return treeKind(mip).road;
}

// A grass mip's far distances to the reach chosen (src/grassreach.h): read, planned, written, and the game's
// level lookup rebuilt. Each time a mip is about to pick its level; nothing until GrassReach was above Game.
bool readFarZ(const void* mip, float* out, int& count) {
    __try {
        const BYTE* m = static_cast<const BYTE*>(mip);
        const uint32_t levels = *reinterpret_cast<const uint32_t*>(m + mipLevelsAt());
        const uint32_t n = *reinterpret_cast<const uint32_t*>(m + mipFarZAt());
        const float* data = *reinterpret_cast<const float* const*>(m + mipFarZAt() + 4);
        if (n != levels || n < 1 || n > static_cast<uint32_t>(grassreach::kMaxLevels) || !data) return false;
        count = static_cast<int>(n);
        for (int i = 0; i < count; i++) out[i] = data[i];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool writeFarZ(void* mip, const float* values, int count) {
    __try {
        BYTE* m = static_cast<BYTE*>(mip);
        float* data = *reinterpret_cast<float* const*>(m + mipFarZAt() + 4);
        for (int i = 0; i < count; i++) data[i] = values[i];
        g_setDistribution(mip, nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void grassReachSee(void* mip) {
    if (!g_grassSeen || !g_setDistribution || !treeKind(mip).grass) return;
    float current[grassreach::kMaxLevels] = {}, out[grassreach::kMaxLevels] = {};
    int count = 0;
    if (!readFarZ(mip, current, count)) return;
    const auto known = g_grassMips.find(mip);
    grassreach::Mip state = known != g_grassMips.end() ? known->second : grassreach::Mip{};
    const grassreach::Plan plan = grassreach::plan(state, known != g_grassMips.end(), current, count, g_grassReach, out);
    if (plan == grassreach::Plan::Refuse) {
        if (g_grassRefused++ < 4) TMVS_LOG("engine: grass reach: mip %p left as it is (%d levels, far distances %.1f .. %.1f)", mip, count, current[0], current[count - 1]);
        return;
    }
    if (g_grassMips.size() >= 65536) g_grassMips.clear();
    g_grassMips[mip] = state;
    if (plan != grassreach::Plan::Write) return;
    if (!writeFarZ(mip, out, count)) {
        g_grassMips.erase(mip);
        return;
    }
    if (g_grassWrites++ < 6)
        TMVS_LOG("engine: grass reach: grass mip %p, %d levels, far distance %.1f -> %.1f (the game's %.1f)", mip, count, current[0], out[0], state.game[0]);
}

// GrassReach's reach and cost in the log (the 2006 engine): each frame the grass mips that picked their blades
// (a level before the empty last one) and the farthest of them, by the distance the level choice measured
// (ESWC's mip: the level at its far distances + 8, that distance at + 12, the block detail scale in it).
// Over kGrassStatFrames frames with grass, logged once after each reach change and each map: what 3x costs
// against Game, and whether blades are picked out to the far distance (my ESWC capture 460, a car's view:
// the ground from 32 to 64 m lies in 44 rows of 1440, from 64 to 96 m in 17, near the horizon).
constexpr int kGrassStatFrames = 600;
std::unordered_set<const void*> g_grassBladesFrame; // the mips with blades this frame (once each: several cameras)
float g_grassFarthestFrame = 0.0f;
struct GrassStats {
    int frames = 0;
    unsigned long long blades = 0;
    unsigned most = 0;
    float farthest = 0.0f;
    bool logged = false;
};
GrassStats g_grassStats;

bool readGrassLevel(const void* mip, uint32_t& levels, uint32_t& level, float& distance) {
    __try {
        const BYTE* m = static_cast<const BYTE*>(mip);
        levels = *reinterpret_cast<const uint32_t*>(m + g_legacy->grass.mipLevels);
        level = *reinterpret_cast<const uint32_t*>(m + g_legacy->grass.mipFarZ + 8);
        distance = *reinterpret_cast<const float*>(m + g_legacy->grass.mipFarZ + 12);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// After a mip's level choice: counted when it is grass and picked its blades.
void grassCountLevel(const void* mip) {
    if (!g_legacy || !g_grassSeen || !treeKind(mip).grass) return;
    uint32_t levels = 0, level = 0;
    float distance = 0.0f;
    if (!readGrassLevel(mip, levels, level, distance) || !levels || level + 1 >= levels) return;
    if (g_grassBladesFrame.size() < 4096) g_grassBladesFrame.insert(mip);
    if (std::isfinite(distance) && distance > g_grassFarthestFrame) g_grassFarthestFrame = distance;
}

// Once a frame (grassReach): the frame's counts into the sums, the line after kGrassStatFrames frames with grass.
void grassStatsFrame(int level) {
    static int s_level = -1;
    static LONG s_map = -1;
    if (level != s_level || s_map != g_mapLoads) {
        g_grassStats = GrassStats{};
        s_level = level;
        s_map = g_mapLoads;
    }
    const unsigned blades = static_cast<unsigned>(g_grassBladesFrame.size());
    const float farthest = g_grassFarthestFrame;
    g_grassBladesFrame.clear();
    g_grassFarthestFrame = 0.0f;
    if (!g_legacy || !g_grassSeen || g_grassStats.logged || blades == 0) return;
    GrassStats& s = g_grassStats;
    s.frames++;
    s.blades += blades;
    s.most = std::max(s.most, blades);
    s.farthest = std::max(s.farthest, farthest);
    if (s.frames < kGrassStatFrames) return;
    s.logged = true;
    float farZ = 0.0f;
    for (const auto& [mip, state] : g_grassMips) farZ = std::max(farZ, state.game[0] * g_grassReach);
    const float scale = g_mipScaleZ && *g_mipScaleZ > 0.0f ? *g_mipScaleZ : 1.0f;
    TMVS_LOG("engine: grass reach %s: over %d frames with grass %.1f grass mips a frame drew their blades (at most %u; %zu known), "
             "the farthest at %.1f against the far distance %.1f (as the level choice measures, block detail scale %.3f taken out)",
             grassreach::kName[std::clamp(level, 0, grassreach::kLevels - 1)], s.frames, static_cast<double>(s.blades) / s.frames, s.most,
             g_grassMips.size(), s.farthest / scale, farZ);
}

// A cell's trees (at most `max`) and their count; false: not readable.
bool cellTrees(const void* cell, const void** out, unsigned max, unsigned& count) {
    count = 0;
    __try {
        const BYTE* c = static_cast<const BYTE*>(cell);
        count = *reinterpret_cast<const uint32_t*>(c + kCellTrees);
        const BYTE* list = *reinterpret_cast<const BYTE* const*>(c + kCellTrees + 4);
        if (count > 4096 || (count && !list)) return false;
        for (unsigned i = 0; i < count && i < max; i++) out[i] = *reinterpret_cast<const void* const*>(list + i * 32 + 4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

RoadCell cellKind(const void* cell) {
    roadForgetOtherMap();
    static const void* trees[512];
    unsigned count = 0;
    const auto known = g_roadCells.find(cell);
    if (!cellTrees(cell, trees, 512, count)) return RoadCell{0, false, false};
    if (known != g_roadCells.end() && known->second.trees == count) return known->second;
    RoadCell kind{count, false, false};
    for (unsigned i = 0; i < count && i < 512 && !(kind.road && kind.grass); i++) {
        if (!trees[i]) continue;
        const TreeKind tree = treeKind(trees[i]);
        kind.road = kind.road || tree.road;
        kind.grass = kind.grass || tree.grass;
    }
    if (g_roadCells.size() < 65536) g_roadCells[cell] = kind;
    return kind;
}

unsigned __fastcall roadQualityDetour(void* mip, void* edx, float minZ) {
    grassReachSee(mip);
    if (g_roadFactor != 1.0f && roadTree(mip)) minZ *= g_roadFactor;
    const unsigned level = g_setQuality(mip, edx, minZ);
    grassCountLevel(mip);
    return level;
}

float* cellThreshold(void* cell) {
    __try {
        float* threshold = reinterpret_cast<float*>(static_cast<BYTE*>(cell) + kCellThreshold);
        return *threshold > 0.0f ? threshold : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// The cell's threshold for its coarse check: raised for a road cell (block detail) or a grass cell (grass
// reach); null when nothing is raised. `saved` the value to put back.
float* raiseCellThreshold(void* cell, float& saved) {
    if (g_roadFactor == 1.0f && g_grassReach == 1.0f) return nullptr;
    const RoadCell kind = cellKind(cell);
    const bool road = kind.road && g_roadFactor != 1.0f, grass = kind.grass && g_grassReach != 1.0f;
    float* threshold = road || grass ? cellThreshold(cell) : nullptr;
    if (!threshold) return nullptr;
    saved = *threshold;
    *threshold = grassreach::cellThreshold(saved, road, 1.0f / g_roadFactor, grass, g_grassReach);
    return threshold;
}

int __fastcall roadCellDetour(void* zone, void* edx, void* cell) {
    float saved = 0.0f;
    float* threshold = raiseCellThreshold(cell, saved);
    const int low = g_cellMipLow(zone, edx, cell);
    if (threshold) *threshold = saved;
    return low;
}

// The 2006 engine: the cell's whole cull-and-render (its coarse check inline), the cell's threshold raised
// around it; and the mip's own level choice (RenderBefore, a vtable slot).
uintptr_t __fastcall legacyCellDetour(void* zone, void* edx, void* cell, uintptr_t flag) {
    float saved = 0.0f;
    float* threshold = raiseCellThreshold(cell, saved);
    const uintptr_t result = g_legacyCell(zone, edx, cell, flag);
    if (threshold) *threshold = saved;
    return result;
}

void __fastcall legacyRenderBeforeDetour(void* mip, void* edx, void* a, void* b, void* c, void* d, void* e, uintptr_t f) {
    grassReachSee(mip);
    g_legacyRenderBefore(mip, edx, a, b, c, d, e, f);
    grassCountLevel(mip);
}

bool callsTo(uintptr_t site, uintptr_t callee) {
    const BYTE* call = reinterpret_cast<const BYTE*>(rebase(site));
    return site && readable(call, 5) && call[0] == 0xE8 &&
           reinterpret_cast<uintptr_t>(call + 5) + static_cast<uintptr_t>(*reinterpret_cast<const int32_t*>(call + 1)) == rebase(callee);
}

bool codeStartsWith(uintptr_t address, const unsigned char* bytes, size_t size) {
    const BYTE* code = reinterpret_cast<const BYTE*>(rebase(address));
    return address && readable(code, size) && memcmp(code, bytes, size) == 0;
}

// Both calls of SetQualityFromMinZ and the cell's, the first time a road step or a grass reach is chosen;
// all or none. Forever only (the 2006 engine: installLegacyGrassHooks).
void installRoadHooks() {
    if (g_roadHooksTried) return;
    g_roadHooksTried = true;
    const size_t index = static_cast<size_t>(g_build - kBuilds);
    if (!callsTo(kRoadQualityCalls[index][0], kSetQualityFromMinZ[index]) || !callsTo(kRoadQualityCalls[index][1], kSetQualityFromMinZ[index]) ||
        !callsTo(kRoadCellCall[index], kCellAreAllMipLow[index])) {
        TMVS_LOG("engine: the mesh level calls differ in this executable: roads like the rest, grass reach off");
        return;
    }
    // the originals first: each call is live the moment it is patched
    g_setQuality = reinterpret_cast<SetQualityFn>(rebase(kSetQualityFromMinZ[index]));
    g_cellMipLow = reinterpret_cast<CellMipLowFn>(rebase(kCellAreAllMipLow[index]));
    if (codeStartsWith(kSetDistribution[index], kSetDistributionStart, sizeof(kSetDistributionStart)))
        g_setDistribution = reinterpret_cast<SetDistributionFn>(rebase(kSetDistribution[index]));
    else
        TMVS_LOG("engine: CPlugTreeVisualMip::SetDistributionFromFarZs differs in this executable, grass reach off");
    patchCall(kRoadQualityCalls[index][0], kSetQualityFromMinZ[index], reinterpret_cast<void*>(&roadQualityDetour), "CHmsZoneVPacker::CellAreAllMipLow's SetQualityFromMinZ");
    patchCall(kRoadQualityCalls[index][1], kSetQualityFromMinZ[index], reinterpret_cast<void*>(&roadQualityDetour), "CPlugTreeVisualMip::RenderBefore's SetQualityFromMinZ");
    patchCall(kRoadCellCall[index], kCellAreAllMipLow[index], reinterpret_cast<void*>(&roadCellDetour), "CHmsZoneVPacker::CellCullAndRenderObjects' CellAreAllMipLow");
    g_mipHooksIn = true;
    TMVS_LOG("engine: mesh level hooks in (level calls and the packed cells' check: roads for block detail, the grass for grass reach)");
}

// The 2006 engine's sites (LegacyEngine::grass), each checked; all or none.
bool legacyGrassSitesMatch() {
    if (!g_legacy || !g_legacy->grass.mipVTable) return false;
    const auto& g = g_legacy->grass;
    void* const* table = reinterpret_cast<void* const*>(rebase(g.mipVTable));
    if (!readable(&table[g.mipRenderBefore.index], sizeof(void*)) ||
        reinterpret_cast<uintptr_t>(table[g.mipRenderBefore.index]) != rebase(g.mipRenderBefore.function))
        return false;
    if (!callsTo(g.qualityCall, g.setQuality)) return false;
    for (uintptr_t site : g.cellCalls) {
        if (!callsTo(site, g.cellRender)) return false;
    }
    return codeStartsWith(g.setDistribution.address, g.setDistribution.bytes, g.setDistribution.size);
}

void installLegacyGrassHooks() {
    if (g_roadHooksTried) return;
    g_roadHooksTried = true;
    if (!legacyGrassSitesMatch()) {
        TMVS_LOG("engine (%s): the grass mips' level choice differs in this exe: grass reach off", g_legacy ? g_legacy->tag : "?");
        return;
    }
    const auto& g = g_legacy->grass;
    g_setQuality = reinterpret_cast<SetQualityFn>(rebase(g.setQuality));
    g_legacyCell = reinterpret_cast<LegacyCellFn>(rebase(g.cellRender));
    g_setDistribution = reinterpret_cast<SetDistributionFn>(rebase(g.setDistribution.address));
    patchEntry(&reinterpret_cast<void**>(rebase(g.mipVTable))[g.mipRenderBefore.index], reinterpret_cast<void*>(&legacyRenderBeforeDetour), g_legacyRenderBefore);
    patchCall(g.qualityCall, g.setQuality, reinterpret_cast<void*>(&roadQualityDetour), "the packed cells' SetQualityFromMinZ");
    for (uintptr_t site : g.cellCalls) patchCall(site, g.cellRender, reinterpret_cast<void*>(&legacyCellDetour), "the packed cells' cull and render");
    g_mipHooksIn = true;
    TMVS_LOG("engine (%s): grass reach hooks in (CPlugTreeVisualMip::RenderBefore slot %d, the packed cells' level choice and check)", g_legacy->tag,
             g.mipRenderBefore.index);
}
} // namespace

namespace {
// The 2006 engine (LegacyEngine::mipScaleZ): one global, no road hooks (the level choice is inside the mip's
// RenderBefore there, roads go like the rest). The base the levels scale is fixed, as on Forever: Sunrise
// and Original have no display setting for it (its setter puts 1.0 back), so 1.0; Nations ESWC copies its
// display config's GeomLodScaleZ into it (ApplySystemConfig), so the value found before the first write.
// A value the game writes later (its TargetFps scales the current value, fmul at ESWC 0x0042eb72) is never
// taken as the base: taking it and scaling it again went smaller with every rewrite. Game and the mod's
// unload put the base back exactly.
float* g_legacyMipScaleZ = nullptr;
bool g_legacyMipScaleZTried = false;
float g_legacyGameScale = 1.0f;

void findLegacyMipScaleZ() {
    if (g_legacyMipScaleZTried || !g_legacy) return;
    g_legacyMipScaleZTried = true;
    const uintptr_t scale = rebase(g_legacy->mipScaleZ);
    const BYTE* code = reinterpret_cast<const BYTE*>(rebase(g_legacy->mipScaleZRead));
    __try {
        if (g_legacy->mipScaleZ && code[0] == 0xd8 && code[1] == 0x0d && *reinterpret_cast<const uintptr_t*>(code + 2) == scale) {
            const float value = *reinterpret_cast<const float*>(scale);
            if (std::isfinite(value) && value >= 0.0f && value <= 16.0f) {
                g_legacyMipScaleZ = reinterpret_cast<float*>(scale);
                g_legacyGameScale = blockdetail::legacyBase(g_legacy->game == legacy::Game::Eswc, value);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    if (g_legacyMipScaleZ)
        TMVS_LOG("engine (%s): block mesh distance scale (CPlugTreeVisualMip::s_ScaleZ) at %p, %.3f: BlockDetail on (roads like the rest)", g_legacy->tag,
                 g_legacyMipScaleZ, g_legacyGameScale);
    else
        TMVS_LOG("engine (%s): block mesh distance scale not found (the mip's level choice differs in this exe): BlockDetail off", g_legacy->tag);
}

void legacyBlockDetail(int level) {
    findLegacyMipScaleZ();
    if (!g_legacyMipScaleZ) return;
    static const char* kName[] = {"Game", "1.5x", "2x", "4x", "Max"};
    static blockdetail::State s_state;
    __try {
        float& scale = *g_legacyMipScaleZ;
        const int before = s_state.level;
        float out = 0.0f;
        bool rewritten = false;
        const blockdetail::Step step = blockdetail::step(s_state, level, g_legacyGameScale, scale, out, rewritten);
        if (step == blockdetail::Step::None) return;
        if (step == blockdetail::Step::Restore) {
            TMVS_LOG("engine: block detail Game: mesh distance scale %.3f -> %.3f (the game's)", scale, out);
        } else if (s_state.level != before) {
            TMVS_LOG("engine: block detail %s: mesh distance scale %.3f -> %.3f", kName[s_state.level], scale, out);
        } else if (rewritten && g_blockDetailRewrites < 8) {
            // the game set it again (its TargetFps, a display setting applied): back to the level of the fixed base
            g_blockDetailRewrites++;
            TMVS_LOG("engine: block detail: the game set the mesh distance scale to %.3f, back to %.3f", scale, out);
        }
        scale = out;
        g_blockDetailLevel = s_state.level;
        g_blockDetailWritten = out;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_legacyMipScaleZ = nullptr;
        TMVS_LOG("engine: block mesh distance scale not writable, BlockDetail off");
    }
}
} // namespace

bool legacyBlockDetailFound() {
    findLegacyMipScaleZ();
    return g_legacyMipScaleZ != nullptr;
}

void blockDetail(int level) {
    if (g_legacy) {
        legacyBlockDetail(level);
        return;
    }
    if (!g_build) return;
    if (!g_mipScaleZTried) {
        g_mipScaleZTried = true;
        const size_t index = static_cast<size_t>(g_build - kBuilds);
        const uintptr_t scale = rebase(kMipScaleZ[index]);
        const BYTE* code = reinterpret_cast<const BYTE*>(rebase(kMipScaleZRead[index]));
        __try {
            if (code[0] == 0xd9 && code[1] == 0x05 && *reinterpret_cast<const uintptr_t*>(code + 2) == scale) g_mipScaleZ = reinterpret_cast<float*>(scale);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
        if (g_mipScaleZ) TMVS_LOG("engine: block mesh distance scale (CPlugTreeVisualMip::s_ScaleZ) at %p, %.3f, the display config's GeomLodScaleZ %.3f", g_mipScaleZ, *g_mipScaleZ, gameGeomLodScaleZ());
        else TMVS_LOG("engine: block mesh distance scale not found (SetQualityFromMinZ differs), BlockDetail off");
    }
    if (!g_mipScaleZ) return;
    level = std::clamp(level, 0, 4);
    // Roads twice as far at 1.5x, 2x and 4x (not at Game, nothing left to gain at Max).
    if (level >= 1 && level <= 3) installRoadHooks();
    g_roadFactor = level >= 1 && level <= 3 && g_setQuality ? kRoadFactor : 1.0f;
    __try {
        float& scale = *g_mipScaleZ;
        if (level == 0) {
            if (g_blockDetailLevel != 0) {
                const float game = gameGeomLodScaleZ();
                TMVS_LOG("engine: block detail Game: mesh distance scale %.3f -> %.3f (the game's)", scale, game);
                scale = game;
                g_blockDetailLevel = 0;
            }
            return;
        }
        static const float kScale[] = {1.0f, 1.0f / 1.5f, 0.5f, 0.25f, 0.0f}; // distance x1.5, x2, x4, always
        static const char* kName[] = {"Game", "1.5x", "2x", "4x", "Max"};
        const float want = kScale[level] * gameGeomLodScaleZ();
        if (level != g_blockDetailLevel) {
            TMVS_LOG("engine: block detail %s: mesh distance scale %.3f -> %.3f", kName[level], scale, want);
            g_blockDetailLevel = level;
        } else if (scale != g_blockDetailWritten && g_blockDetailRewrites < 8) {
            // the game set it again (its display settings applied, or its TargetFps)
            g_blockDetailRewrites++;
            TMVS_LOG("engine: block detail: the game set the mesh distance scale to %.3f, back to %.3f", scale, want);
        }
        scale = want;
        g_blockDetailWritten = want;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_mipScaleZ = nullptr;
        TMVS_LOG("engine: block mesh distance scale not writable, BlockDetail off");
    }
}

void restoreBlockDetail() {
    // The mod's unload (a Horizon module unloaded, F7 does not come here): the game's value back exactly.
    if (g_blockDetailLevel != 0) blockDetail(0);
}

bool legacyGrassReachFound() {
    static int s_found = -1;
    if (s_found < 0) {
        s_found = legacyGrassSitesMatch() ? 1 : 0;
        if (g_legacy)
            TMVS_LOG("engine (%s): grass mips' level choice %s", g_legacy->tag,
                     s_found ? "found (RenderBefore, the packed cells): GrassReach on" : "not known in this exe: GrassReach off");
    }
    return s_found == 1;
}

void grassReach(int level) {
    level = std::clamp(level, 0, grassreach::kLevels - 1);
    static int s_level = 0;
    if (level > 0 && !g_grassSeen) {
        // The hooks the first time it is above Game (and kept: going back to Game puts each mip's values back
        // the next time it is drawn).
        if (g_legacy) {
            if (legacyGrassReachFound()) installLegacyGrassHooks();
        } else if (g_build) {
            installRoadHooks();
        }
        g_grassSeen = g_mipHooksIn && g_setDistribution;
        if (!g_grassSeen && s_level == 0) TMVS_LOG("engine: grass reach %s: not possible here (see above), the game's grass", grassreach::kName[level]);
    }
    if (level != s_level) {
        if (g_grassSeen) {
            TMVS_LOG("engine: grass reach %s: the grass mips' far distances times %.1f (%zu grass mips known, each changed when it is next drawn)",
                     grassreach::kName[level], grassreach::reach(level), g_grassMips.size());
        }
        s_level = level;
    }
    g_grassReach = g_grassSeen ? grassreach::reach(level) : 1.0f;
    grassStatsFrame(level);
}

void restoreGrassReach() {
    // The mod's unload: every grass mip still holding our values gets the game's back (checked first: the
    // values must still be the ones written, a mip freed since is skipped).
    if (!g_grassSeen) return;
    unsigned restored = 0;
    for (auto& [mip, state] : g_grassMips) {
        if (state.reach == 1.0f) continue;
        float current[grassreach::kMaxLevels] = {};
        int count = 0;
        if (!readFarZ(mip, current, count) || !grassreach::isOurs(state, current, count)) continue;
        if (writeFarZ(const_cast<void*>(mip), state.game, count)) restored++;
    }
    g_grassMips.clear();
    g_grassReach = 1.0f;
    g_grassSeen = false;
    TMVS_LOG("engine: grass reach: the game's far distances back on %u grass mips", restored);
}

void skipGameFx(bool skip) {
    if (skip != g_skipGameFx && (g_fxCanActive[0] || g_fxCanActive[1])) TMVS_LOG("engine: game FX post-processing %s", skip ? "skipped" : "back on");
    g_skipGameFx = skip;
}

bool freeCamActive() {
    // The flag itself, not only the last call: the camera may be gone with its replay.
    const BYTE* camera = static_cast<const BYTE*>(g_freeCam);
    const size_t active = g_legacy ? g_legacy->cameraIsActive : kFreeCamActive;
    return camera && readable(camera + active, sizeof(int)) && *reinterpret_cast<const int*>(camera + active) == 1;
}

bool cinematicActive() {
    // TM Nations ESWC: watching is a replay played by the app's clip viewer (watched or shot) or the
    // replay editor; without its readers, as without hooks below.
    if (g_legacy) return g_legacyState.clipViewer || g_legacyState.replayPlays || g_legacyState.replayEditor || legacyReplayInRace();
    // Without the hooks there is no way to tell: treat everything as cinematic, so the
    // settings behave as before.
    if (!g_tracksUpdate && !g_updateCams && !g_doShoot) return true;
    return g_lastCinematic != 0 && GetTickCount() - g_lastCinematic < 500;
}

bool clipInRace() {
    // The map's own clips (in-game triggers) only run the clip player; replays, the end of race
    // replay and the editor also run the clip viewer's cameras (my log: "sources 3"
    // there, "sources 1" for the clips on the track). The race checks its player's trigger zones
    // every frame it runs, also while such a clip plays.
    const DWORD now = GetTickCount();
    if (g_legacy) return false; // no clips of the map in the 2006 engine's races
    if (!cinematicActive() || !g_tracksUpdate || (g_lastNotClip != 0 && now - g_lastNotClip < 500)) return false;
    return g_racePlayer && now - g_racePlayerTick <= 300;
}

unsigned cinematicSources() {
    const unsigned s = g_cinematicSources;
    g_cinematicSources = 0;
    return s;
}

void setVideoFileHooks(const VideoFileHooks& hooks) {
    g_videoFile = hooks;
}

bool setVideoSound(bool on) {
    if (g_legacy || !g_doShoot || !g_shooter || g_engineFrames - g_shootFrame > 3) return false;
    BYTE* shooter = static_cast<BYTE*>(g_shooter);
    __try {
        if (!readable(shooter, kShooterParams + sizeof(void*))) return false;
        BYTE* params = *reinterpret_cast<BYTE* const*>(shooter + kShooterParams);
        if (!params || !readable(params, kVideoParamsSize)) return false;
        int* sound = reinterpret_cast<int*>(params + 0x34);
        if (*sound != 0 && *sound != 1) return false; // not the boolean we know
        *sound = on ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

bool takeExportWithoutEnd() {
    const bool was = g_exportWithoutEnd;
    g_exportWithoutEnd = false;
    return was;
}

bool videoFileHooked() {
    return g_aviOpen && g_aviVideoOpen && g_aviVideoWrite && g_aviAudioOpen && g_aviAudioWrite && g_aviDestroy;
}

namespace {
// The 2006 engine's "Shoot video" (static analysis 2026-11-12, the same code in the three games): the
// app keeps its shooter (one per export, from the dialog's OK to its final message) at gameShooter;
// SetParams copied the dialog's values into it as ints: sound +0x20, clip start / now / end +0x24 /
// +0x28 / +0x2c (ms), fps +0x40, width +0x44, height +0x48 (both rounded up to 16), HQ +0x4c, its AA
// level +0x50 (n = AA + 1 samples a side, at most 5), motion blur +0x54 (sub-frames with n n >= 9).
// While the frames are made the viewport's video output is requested and its stream open (the two
// flags), and the core's fixed tick steps the game: +0x40 ms and +0x44 / 2^31 per update, 0 when off
// (the sound pass then plays the clip in real time), its tick +0x80. Read only: nothing is hooked.
bool legacyVideoExport(VideoExport& out) {
    const LegacyEngine& e = *g_legacy;
    if (!e.gameShooter || !g_legacyViewport) return false;
    __try {
        const BYTE* game = *reinterpret_cast<const BYTE* const*>(rebase(e.gamePointer));
        if (!game || legacyClassId(game) != kLegacyGame.id) return false;
        const BYTE* shooter = *reinterpret_cast<const BYTE* const*>(game + e.gameShooter);
        if (!shooter || *reinterpret_cast<const uintptr_t*>(shooter) != rebase(e.shooterVTable)) return false;
        const auto at = [shooter](size_t offset) { return *reinterpret_cast<const int*>(shooter + offset); };
        out.fps = static_cast<float>(at(0x40));
        out.width = at(0x44);
        out.height = at(0x48);
        out.hq = at(0x4c) != 0;
        const int aa = at(0x50);
        out.hqSamples = out.hq && aa > 0 ? (aa + 1 > 5 ? 5 : aa + 1) : 1;
        out.hqMotionBlur = at(0x54) != 0;
        out.sound = at(0x20) != 0;
        out.clipStart = static_cast<DWORD>(at(0x24)) / 1000.0;
        out.clipStop = static_cast<DWORD>(at(0x2c)) / 1000.0;
        if (out.fps < 1.0f || out.fps > 1000.0f || out.width < 16 || out.height < 16 || out.width > 16384 || out.height > 16384) {
            out = VideoExport();
            return false;
        }
        const int samples = out.hqSamples * out.hqSamples;
        out.subFrames = samples >= 9 && out.hqMotionBlur;
        out.samplesPerFrame = samples > 1 && !out.subFrames ? samples : 1;
        out.samplesPerVideoFrame = out.subFrames ? samples : 1;
        const BYTE* viewport = static_cast<const BYTE*>(g_legacyViewport);
        const bool frames = *reinterpret_cast<const DWORD*>(viewport + e.viewportVideoRequested) != 0 &&
                            *reinterpret_cast<const DWORD*>(viewport + e.viewportVideoOpen) != 0;
        const BYTE* core = *reinterpret_cast<const BYTE* const*>(rebase(e.corePointer));
        if (frames && core) {
            const DWORD ms = *reinterpret_cast<const DWORD*>(core + 0x40);
            const DWORD fraction = *reinterpret_cast<const DWORD*>(core + 0x44);
            out.step = (static_cast<double>(ms) + static_cast<double>(fraction) / 2147483648.0) / 1000.0;
            if (out.step > 1.0) out.step = 0.0; // not a frame step: the real clock
            out.gameClock = static_cast<double>(*reinterpret_cast<const DWORD*>(core + 0x80)) / 1000.0;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = VideoExport();
        return false;
    }
    return true;
}
} // namespace

bool videoExport(VideoExport& out) {
    out = VideoExport();
    if (g_legacy) return legacyVideoExport(out);
    // Counted in frames, not ms: one frame of a 4K export with supersampling takes seconds.
    if (!g_doShoot || !g_shooter || g_engineFrames - g_shootFrame > 3) return false;
    const BYTE* shooter = static_cast<const BYTE*>(g_shooter);
    __try {
        if (!readable(shooter, kShooterParams + sizeof(void*))) return false; // covers the clip times too
        const BYTE* params = *reinterpret_cast<const BYTE* const*>(shooter + kShooterParams);
        if (!params || !readable(params, kVideoParamsSize)) return false;
        const auto at = [params](size_t offset) { return *reinterpret_cast<const int*>(params + offset); };
        out.fps = static_cast<float>(at(0x14));
        out.width = at(0x18);
        out.height = at(0x1c);
        out.hq = at(0x20) != 0;
        out.hqSamples = out.hq && at(0x24) > 1 ? (at(0x24) > 11 ? 11 : at(0x24)) : 1;
        out.hqMotionBlur = at(0x28) != 0;
        out.stereo = at(0x38);
        out.sound = at(0x34) != 0;
        out.writesVideo = *reinterpret_cast<const int*>(shooter + kShooterNoVideo) == 0;
        out.clipStart = *reinterpret_cast<const DWORD*>(shooter + kShooterClipStart) / 1000.0;
        out.clipStop = *reinterpret_cast<const DWORD*>(shooter + kShooterClipStop) / 1000.0;
        // Not the dialog's numbers (another build, a patched game): no export as far as we know.
        if (out.fps < 1.0f || out.fps > 1000.0f || out.width < 16 || out.height < 16 || out.width > 16384 || out.height > 16384) return false;
        const int samples = out.hqSamples * out.hqSamples;
        out.subFrames = samples > 1 && out.hqMotionBlur && samples >= 9 && out.writesVideo;
        out.samplesPerFrame = samples > 1 && !out.subFrames ? samples : 1;
        out.samplesPerVideoFrame = out.subFrames ? samples : 1;
        const BYTE* const* core = reinterpret_cast<const BYTE* const*>(rebase(g_build->coreCmdBuffer));
        if (readable(core, sizeof(void*)) && *core && readable(*core, kCoreTickTime + sizeof(DWORD))) {
            const DWORD ms = *reinterpret_cast<const DWORD*>(*core + kCoreFixedMs);
            const DWORD fraction = *reinterpret_cast<const DWORD*>(*core + kCoreFixedFraction);
            out.step = (static_cast<double>(ms) + static_cast<double>(fraction) / 2147483648.0) / 1000.0;
            if (out.step > 1.0) out.step = 0.0; // not a frame step: the real clock
            out.gameClock = static_cast<double>(*reinterpret_cast<const DWORD*>(*core + kCoreTickTime)) / 1000.0;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = VideoExport();
        return false;
    }
    return true;
}

} // namespace engine
} // namespace tmshaders
