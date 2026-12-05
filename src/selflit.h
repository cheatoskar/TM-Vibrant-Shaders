#pragma once
#include <cwchar>

// Booster pads (engine::selfLitDecal): which material is one, from file names only. Free of the game
// and Direct3D so tools/selflittest.cpp can run it on the names of my captures.
//
// What my F12 captures (hundreds of .mat tables, TMNF/TMUF) show: every pad material has "Turbo" in its
// shader file (TurboRoulette) or in its DIFFUSE texture, the first one the game lists (StadiumRoadTurboD,
// StadiumRoadDirtTurboD, IslandHighWayTurbo/2, IslandPlateformTurbo/2, BayTurbo/2, AlpineRoadWoodTurboDiffuse,
// StadiumRoadTurboRouletteD). Not a pad although "Turbo" is in a later texture: Stadium's FreeWheeling blocks
// (StadiumRoadFreeWheelingD, S and the pad's StadiumRoadTurboN normal map): a free-wheeling zone has no glow.
// So the shader's file name or the first texture's counts, not every texture's. Only file names (a folder
// named Turbo does not count), case ignored.
namespace tmshaders {
namespace selflit {

inline bool nameHasTurbo(const wchar_t* text) {
    if (!text) return false;
    for (const wchar_t* c = text; *c; c++) {
        if (!_wcsnicmp(c, L"turbo", 5)) return true;
    }
    return false;
}

// The part after the last backslash.
inline const wchar_t* fileName(const wchar_t* path) {
    const wchar_t* slash = path ? wcsrchr(path, L'\\') : nullptr;
    return slash ? slash + 1 : path;
}

// shaderPath: the shader file's path; textures: the material's texture files, "; " between them
// (engine::materialTextures), the diffuse first. Menu shaders never count.
inline bool isBoosterPad(const wchar_t* shaderPath, const wchar_t* textures) {
    if (shaderPath && wcsstr(shaderPath, L"\\Menu")) return false;
    if (nameHasTurbo(fileName(shaderPath))) return true;
    if (!textures || !*textures) return false;
    wchar_t first[512] = {};
    const wchar_t* end = wcsstr(textures, L"; ");
    const size_t length = end ? static_cast<size_t>(end - textures) : wcslen(textures);
    if (length >= 512) return false;
    wmemcpy(first, textures, length);
    return nameHasTurbo(fileName(first));
}

} // namespace selflit
} // namespace tmshaders
