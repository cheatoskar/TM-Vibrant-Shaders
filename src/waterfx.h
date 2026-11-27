#pragma once
#include <cstdint>
#include <string>
#include <vector>

// The pictures the water effects (splash, wake, foam, clear water) draw with, in one small texture:
// r the droplet (a soft sprite with a highlight), g the foam (tiles), b and a the ripple's slope
// (the normal map's x and y, 0.5 = flat; tiles). Each comes from a file of the same name in the
// textures folder (TMVS/textures/water/water_droplet.png, water_foam.png, water_ripple.png; PNG,
// JPEG, TGA or BMP, any size) when it is there, else it is made here, so the built-in look needs
// no files at all. A texture pack drops its own into that folder.
namespace tmshaders {
namespace waterfx {

constexpr int kAtlasSize = 128;

// kAtlasSize^2 texels in A8R8G8B8 layout (a << 24 | r << 16 | g << 8 | b), rows top-down.
// `folder` empty: the built-in pictures only. `report` (if given) says where each came from.
std::vector<uint32_t> buildAtlas(const std::wstring& folder, std::string* report = nullptr);

// The waves of open water (WaterSurfaces): one tile of a wave field's slope, kWaveSize^2 texels,
// r = slope along the tile's x, g = along its y (0.5 = flat, 0 and 1 = -1 and +1; the field's RMS
// is kWaveRms of that), b = 1 (an unbound sampler reads 0 there: no waves). Sums of a few hundred
// waves of random direction, length and phase that all fit the tile, so it tiles without a seam
// and shows no single wave length (the four even cosines before formed a checker in the distance). Level 0 first, then every mip level down to 1x1, each
// the mean of the one above: far away the waves average out to calm water instead of aliasing.
constexpr int kWaveSize = 128;
constexpr float kWaveRms = 0.22f;
std::vector<std::vector<uint32_t>> buildWaves();

} // namespace waterfx
} // namespace tmshaders
