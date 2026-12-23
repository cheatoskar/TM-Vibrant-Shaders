#pragma once
#include <cstdint>

struct IDirect3DDevice9;

// EvenBlockLight in the game: finds the map's lightmap texture and the blocks on it, and takes the doubled light off
// (evenlight.h has the rule). Only the texture in memory changes, never the game's files, and turning it off puts the
// game's own light back. Forever only.
namespace tmshaders {
namespace blocklight {

// engine.cpp, from CHmsPackLightMap::CacheIsUpToDate, which the game asks at every map load: its CHmsPackLightMap.
void setLightMap(const void* packLightMap);

// Once a frame, on the game's render thread; works with the shaders off too.
void frame(IDirect3DDevice9* device, bool on);

} // namespace blocklight
} // namespace tmshaders
