#pragma once
#include <cstdint>
#include <vector>

// Even light over block borders (EvenBlockLight). In the game's own sunset and night lightmaps some platform floors are
// about twice as bright as the next block: a block with levels of detail has them on the same texels, and the light of
// the sun and the lamps is in there once per level. evenOut finds such floors by their levels and by the jump towards a
// neighbour without levels, and takes the extra light out; what no neighbour confirms stays. The same rule as OpenTMF's
// (even_light.rs). Works on a copy in memory, never on the game's files. No Direct3D and no engine here: tested by
// tools/evenlighttest.cpp.
namespace tmshaders {
namespace evenlight {

struct Vec3 { float x = 0.0f, y = 0.0f, z = 0.0f; };
struct Vec2 { float x = 0.0f, y = 0.0f; };

// A triangle of a block's mesh, at its place in the world (m) and in the atlas (0..1, as the texture is sampled).
struct Tri {
    Vec3 p[3];
    Vec2 uv[3];
    uint32_t block = 0;    // one per atlas cell
    uint32_t material = 0; // one per material file
    uint32_t level = 0;    // of detail, 0 = the finest
};

// The atlas, BC1 (DXT1), each mip level packed (no row padding).
struct Atlas {
    int width = 0, height = 0;
    std::vector<std::vector<uint8_t>> mips;
};

struct Result {
    int floors = 0;  // floors with several levels of detail
    int evened = 0;  // ... whose light was doubled
    int blocks = 0;  // BC1 blocks changed
};

// Only platforms: the jumps of dirt and inflatables just move to the next block, and most roads with one are brighter
// than one neighbour and darker than another. `path`: the material's file, any case.
bool isPlatform(const wchar_t* path);
// The texture coordinates a sampler of the game reads (its CPlugBitmapAddress' flags); -1: none (generated ones).
inline int coordinateSet(uint32_t flags) { const int set = flags >> 15 & 31; return set == 31 ? -1 : set; }

// `platform[m]`: material m is one. Needed in `tris`: all triangles of the blocks with several levels of a platform, and
// the level 0 platform triangles of the others.
Result evenOut(const std::vector<Tri>& tris, const std::vector<bool>& platform, Atlas& atlas);

// Whether the atlas holds the sky's and the sun's shading as red and green (day, sunrise) instead of light: no blue.
bool isOcclusion(const Atlas& atlas);

// For the test: one block of 16 colours (0..255, row by row), and back.
void encodeBc1(const Vec3 px[16], uint8_t out[8]);
void decodeBc1(const uint8_t in[8], Vec3 px[16]);

} // namespace evenlight
} // namespace tmshaders
