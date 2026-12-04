#pragma once
// Water look Calm (WaterLook 3, WaterCalm) on ManiaPlanet: the engine's water surface
// (Tech3/Sea_DefWrite_p and the other Tech3/Sea* shaders) with its fine ripples smoothed, as TMNF's
// Calm does with its water. For the surface's draw the water's normal map (the texture the shader
// binds as TMapNormal) is read from a softer mip level: its resource's minimum LOD is set to
// WaterCalm x 4 (ID3D11DeviceContext::SetResourceMinLOD) and put back right after the draw. Only that
// texture of that draw: nothing in the game's memory changes, no shader is replaced. Its
// refraction (bent by the same normals) calms down with it; the engine's reflection and Fresnel stay.
#include <d3d11.h>
#include <cstdint>

namespace tmvs_mp {
namespace watercalm {

// The engine's water surface shaders (by name, from the GpuCache table).
bool isSurfaceShader(const char* name);
// Before such a draw: the normal map at `slot` of the pixel shader from `calm` x 4 mips on (calm
// 0..1). True: call end() right after the draw.
bool begin(ID3D11DeviceContext* ctx, uint8_t slot, float calm);
void end(ID3D11DeviceContext* ctx);

} // namespace watercalm
} // namespace tmvs_mp
