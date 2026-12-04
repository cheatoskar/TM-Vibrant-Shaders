#pragma once
// TMNF's engine settings on ManiaPlanet (ManiaPlanet.exe x64, the last build: 31,314,016 bytes):
// View distance (ViewDistance) and Block detail (BlockDetail). Both write into the game's memory,
// only while the setting is chosen (the defaults write nothing), and put the game's own values back
// when it goes back to Full or Game. The code they rely on is checked first (its bytes in this build):
// another build keeps them hidden in the menu and says so in the log.
//
// View distance: CHmsCamera (0x06001000) has ZClipEnable (0x254) and ZClipValue (0x258), as its
// reflection table names them. The camera's frustum code (RVA 0x1CF292: cmp dword [rbx+254h], 0)
// takes, with ZClipEnable set, min(ZClipValue, the camera's far x 0.99) as the frustum's far plane
// (and keeps it in ZClipValue): the far plane the zones and their blocks are culled against. The
// game's own setting (the display config's ZClip: Disable, Auto, Fixed with ZClipNbBlock) sets the
// same two fields. Only the main camera (CGameCtnApp::GameCamera -> CSceneCamera -> CHmsCamera, as in
// gamecamera.cpp); reflections and shadow maps keep theirs.
//
// Block detail: the block meshes' distance scale. The display config's GeomLodScaleZ
// (CSystemConfigDisplay 0x0B013000 +0xD4) goes through a setter (RVA 0x2F86F0) into a global (RVA
// 0x1B41A50) and, times a second factor (0x1B41A54, normally 1), into the scale the level choice
// multiplies the distance by (0x1B41A58; e.g. RVA 0x5BC4B4: mulss xmm6, [scale]). Smaller is finer:
// 0.5 keeps the smooth meshes to twice the distance, 0 always. Drawing only.
#include <cstdint>

namespace tmshaders {
struct Settings;
}

namespace tmvs_mp {
namespace tweaks {

// The menu shows ViewDistance and BlockDetail only where their code was found in this build.
bool supports(const char* key);
// Once a frame at Present (after the frame, before the next one is computed). photoOrVideo: photo
// mode or the video export (view distance off, as in TMNF).
void tick(const tmshaders::Settings& s, bool photoOrVideo);

} // namespace tweaks
} // namespace tmvs_mp
