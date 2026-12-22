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

// See-through glass of the scenery: Stadium's roof panels (StadiumWarpGlassD) and the control tower's windows
// (StadiumControlGlassD), drawn blended without depth writes (my capture 425: material flags 4, no depth). The
// readable depth kept the sky behind them, so the mod's own sky (SkyMode) was drawn over the glass and the roof
// panels showed plain sky (my screen 425; the game's image of capture 425 has the glass). Told by "Glass" in
// the diffuse (first) texture's file name, case ignored; never a car's (Vehicles: the car's glass is the car's
// class) nor the menu's.
inline bool nameHasGlass(const wchar_t* text) {
    if (!text) return false;
    for (const wchar_t* c = text; *c; c++) {
        if (!_wcsnicmp(c, L"glass", 5)) return true;
    }
    return false;
}

inline bool isSceneryGlass(const wchar_t* shaderPath, const wchar_t* textures) {
    if (shaderPath && (wcsstr(shaderPath, L"\\Menu") || wcsstr(shaderPath, L"Vehicles\\") || wcsstr(shaderPath, L"Vehicles/"))) return false;
    if (!textures || !*textures) return false;
    wchar_t first[512] = {};
    const wchar_t* end = wcsstr(textures, L"; ");
    const size_t length = end ? static_cast<size_t>(end - textures) : wcslen(textures);
    if (length >= 512) return false;
    wmemcpy(first, textures, length);
    if (wcsstr(first, L"Vehicles\\") || wcsstr(first, L"Vehicles/")) return false;
    return nameHasGlass(fileName(first));
}

// The game's clouds in Stadium (CSceneMobilClouds: a grid of sprite clusters around the camera): the shader
// files Clouds.Shader and CloudsPC2.Shader. In the packs of both games only their material uses these two, and
// only the clouds' own meshes use that; no other shader's name starts so. The dome's painted clouds, the cloud
// shadows on the ground (textures named Clouds) and the menu's shaders are none of them.
inline bool isGameClouds(const wchar_t* shaderPath) {
    const wchar_t* file = fileName(shaderPath);
    return file && !_wcsnicmp(file, L"Clouds", 6) && wcsstr(file, L".Shader") && !wcsstr(shaderPath, L"\\Menu");
}

// TMUF's TurboRoulette is not a decal: it is the road surface itself (TDiff_Spec_Nrm TLight CSpecSoft
// TurboRoulette), drawn without depth writes. Whatever the game draws after it and behind it then still passes
// the depth test: the stadium's floodlight glows (TAdd and TAdd ZBias, StadiumWarpSpotsGlow, added light) lie on
// the pad as white bars (my capture 429: in the game's own image and in its added light, .add16). Its draw
// writes depth while the effects are on (padDrawWritesDepth); a decal pad over a road keeps the game's states
// (its depth is the road's anyway, and tyre marks drawn over it must not lose to it).
inline bool padIsRoadSurface(const wchar_t* shaderPath) {
    const wchar_t* file = fileName(shaderPath);
    if (!file) return false;
    for (const wchar_t* c = file; *c; c++) {
        if (!_wcsnicmp(c, L"turboroulette", 13)) return true;
    }
    return false;
}

// A pad draw's render states, as Direct3D 9 numbers (no Direct3D header here).
struct PadStates {
    unsigned long zEnable = 0, zWrite = 0, zFunc = 0;   // D3DRS_ZENABLE, ZWRITEENABLE, ZFUNC
    unsigned long blend = 0, srcBlend = 0, destBlend = 0; // ALPHABLENDENABLE, SRCBLEND, DESTBLEND
    unsigned long colourWrite = 0;                      // COLORWRITEENABLE
};

// Does the pad's copy into the readable depth (MSAA) write its depth? TMUF's TurboRoulette pad is the road
// surface itself and draws without depth writes (my captures 400 and 415: flags 12 in the .mat table, and
// under it the readable depth held the sea 40 m below or a structure under the block). So the effects took
// the pad for the sea: the water's reflection and haze on it, a lighter rectangle where the sea lies below
// (screen 415), "looking into the water through the booster". The copy writes the pad's depth when its draw
// tests depth (LESS, EQUAL or LESSEQUAL: 2, 3, 4), writes colour and is no added light: opaque, or blended
// with SRCALPHA (5) and not onto ONE (2); such a draw gets the alpha test of padCopyAlphaTest, so its clear rim
// stays out. Only the readable depth changes, the game's image and depth stay its own.
inline bool padCopyWritesDepth(const PadStates& s) {
    if (!s.zEnable || s.zWrite || !(s.colourWrite & 0x7)) return false;
    if (s.zFunc != 2 && s.zFunc != 3 && s.zFunc != 4) return false;
    if (!s.blend) return true;
    return s.srcBlend == 5 && s.destBlend != 2;
}

} // namespace selflit
} // namespace tmshaders
