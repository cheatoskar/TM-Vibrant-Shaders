// Booster pad rule test (src/selflit.h): the material names are the ones my F12 captures list (TMNF/TMUF,
// capture_NNN.mat). A pad keeps the game's own light (no shadows, no night on it); the road, the
// FreeWheeling zones, the banners and the menu do not. Exit code 0 = all passed.
#include "selflit.h"
#include <cstdio>

using tmshaders::selflit::isBoosterPad;

namespace {

int g_failed = 0;

#define CHECK(cond)                                                \
    do {                                                           \
        if (!(cond)) {                                             \
            std::printf("FAILED line %d: %s\n", __LINE__, #cond); \
            g_failed++;                                            \
        }                                                          \
    } while (0)

const wchar_t* const kStadiumShader = L"C:\\Program Files (x86)\\TmUnitedForever\\GameData\\Techno2\\Media\\Shader\\TDiff_Spec_Nrm TOcc CSpecSoft PC3.Shader.Gbx";
const wchar_t* const kLightShader = L"C:\\Program Files (x86)\\TmUnitedForever\\GameData\\Techno2\\Media\\Shader\\TDiff_Spec_Nrm TLight CSpecSoft PC3.Shader.Gbx";
const wchar_t* const kRouletteShader = L"C:\\Program Files (x86)\\TmUnitedForever\\GameData\\Techno2\\Media\\Shader\\TDiff_Spec_Nrm TLight CSpecSoft TurboRoulette PC3.Shader.Gbx";
const wchar_t* const kIslandShader = L"C:\\Program Files (x86)\\TmUnitedForever\\GameData\\Techno\\Media\\Shader\\TDiffG PX2 CSpecL_Pixel PC3.Shader.Gbx";

} // namespace

int main() {
    // The pads of my captures: Turbo in the diffuse texture (first in the list).
    CHECK(isBoosterPad(kStadiumShader, L"C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadTurboD.Texture.gbx; C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadTurboS.Texture.gbx; C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadTurboN.Texture.gbx; C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadO.Texture.gbx"));
    CHECK(isBoosterPad(kLightShader, L"C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadTurboD.Texture.gbx; C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadL.Texture.gbx"));
    CHECK(isBoosterPad(kStadiumShader, L"C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadDirtTurboD.Texture.gbx; C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadDirtTurboN.Texture.gbx"));
    CHECK(isBoosterPad(kIslandShader, L"C:\\GD\\Island\\Media\\Texture\\IslandHighWayTurbo.Texture.gbx; C:\\GD\\Island\\Media\\Moods\\Night\\Clouds.Texture.Gbx"));
    CHECK(isBoosterPad(kIslandShader, L"C:\\GD\\Island\\Media\\Texture\\IslandPlateformTurbo2.Texture.gbx"));
    CHECK(isBoosterPad(kIslandShader, L"C:\\GD\\Bay\\Media\\Texture\\BayTurbo.Texture.gbx; C:\\GD\\Bay\\Media\\Moods\\Sunrise\\Clouds.Texture.Gbx"));
    CHECK(isBoosterPad(kIslandShader, L"Texture\\AlpineRoadWoodTurboDiffuse.Texture.gbx; Texture\\CubeNxNyNz.Texture.Gbx"));
    CHECK(isBoosterPad(L"C:\\GD\\Techno\\Media\\Shader\\PreLight PC3.Shader.Gbx", L"C:\\GD\\Island\\Media\\Texture\\IslandHighWayTurbo.Texture.gbx"));
    // The TurboRoulette decal: its shader's name, with or without a readable texture list.
    CHECK(isBoosterPad(kRouletteShader, L"C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadTurboRouletteD.Texture.gbx; C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadTurboN.Texture.gbx"));
    CHECK(isBoosterPad(kRouletteShader, L""));
    CHECK(isBoosterPad(kRouletteShader, nullptr));
    // Case ignored.
    CHECK(isBoosterPad(kIslandShader, L"C:\\GD\\Island\\Media\\Texture\\islandplateformTURBO.texture.gbx"));

    // Not pads. FreeWheeling blocks carry the pad's normal map as their third texture: no glow.
    CHECK(!isBoosterPad(kStadiumShader, L"C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadFreeWheelingD.Texture.gbx; C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadFreeWheelingS.Texture.gbx; C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadTurboN.Texture.gbx"));
    CHECK(!isBoosterPad(kLightShader, L"C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadFreeWheelingD.Texture.gbx; C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadTurboN.Texture.gbx; C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadL.Texture.gbx"));
    // The plain road, the border, the grass, the car.
    CHECK(!isBoosterPad(kStadiumShader, L"C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadMainD.Texture.gbx; C:\\GD\\Stadium\\Media\\Texture\\StadiumRoadMainS.Texture.gbx"));
    CHECK(!isBoosterPad(kStadiumShader, nullptr));
    CHECK(!isBoosterPad(kStadiumShader, L""));
    CHECK(!isBoosterPad(L"C:\\GD\\Vehicles\\Media\\Shader\\SportCarSkinPC3.Shader.Gbx", L"C:\\GD\\Vehicles\\Media\\Texture\\SportCarSkinD.Texture.gbx"));
    CHECK(!isBoosterPad(nullptr, nullptr));
    // A folder named Turbo is not a file name (neither of the shader nor of the texture).
    CHECK(!isBoosterPad(L"C:\\GD\\Turbo\\Shader\\TDiff PC3.Shader.Gbx", L"C:\\GD\\Turbo\\Texture\\StadiumRoadMainD.Texture.gbx"));
    // Menu shaders never count.
    CHECK(!isBoosterPad(L"C:\\GD\\Menu\\Shader\\TurboMenu.Shader.Gbx", L"C:\\GD\\Menu\\Texture\\TurboD.Texture.gbx"));
    // A very long first name is not cut into a false match.
    {
        wchar_t longName[700] = {};
        for (int i = 0; i < 600; i++) longName[i] = L'a';
        CHECK(!isBoosterPad(kStadiumShader, longName));
    }
    // ESWC's banners (StadiumTurboStands2 and the like) are materials with other file names: their
    // textures are Warp ones. The legacy engines are left out anyway (engine::selfLitOf).
    CHECK(!isBoosterPad(kStadiumShader, L"Texture\\StadiumWarpStands2D.Texture.gbx"));
    CHECK(!isBoosterPad(kStadiumShader, L"Texture\\StadiumWarpSpotsD.Texture.gbx; Texture\\StadiumWarpAuventAlphaD.Texture.gbx"));

    // The pad's copy into the readable depth (MSAA): its depth written where its own draw writes none.
    {
        using tmshaders::selflit::PadStates;
        using tmshaders::selflit::padCopyWritesDepth;
        PadStates opaque;
        opaque.zEnable = 1;
        opaque.zWrite = 0;
        opaque.zFunc = 4; // LESSEQUAL
        opaque.colourWrite = 0xF;
        CHECK(padCopyWritesDepth(opaque)); // TurboRoulette as my captures 400/415 show it: no depth writes
        PadStates writes = opaque;
        writes.zWrite = 1;
        CHECK(!padCopyWritesDepth(writes)); // writes its depth already: the copy as it is
        PadStates noTest = opaque;
        noTest.zEnable = 0;
        CHECK(!padCopyWritesDepth(noTest)); // drawn over everything: no surface to keep
        PadStates always = opaque;
        always.zFunc = 8; // ALWAYS
        CHECK(!padCopyWritesDepth(always));
        PadStates greater = opaque;
        greater.zFunc = 5; // GREATER
        CHECK(!padCopyWritesDepth(greater));
        PadStates decal = opaque;
        decal.blend = 1;
        decal.srcBlend = 5;  // SRCALPHA
        decal.destBlend = 6; // INVSRCALPHA
        CHECK(padCopyWritesDepth(decal)); // the decal over the road, alpha-tested in the copy
        PadStates glow = decal;
        glow.destBlend = 2; // ONE: light added on top
        CHECK(!padCopyWritesDepth(glow));
        PadStates additive = opaque;
        additive.blend = 1;
        additive.srcBlend = 2; // ONE
        additive.destBlend = 2;
        CHECK(!padCopyWritesDepth(additive));
        PadStates noColour = opaque;
        noColour.colourWrite = 0x8; // alpha only
        CHECK(!padCopyWritesDepth(noColour));
    }

    {
        // Scenery glass (capture 425): the roof panels and the control tower's windows; not the awning, not a car.
        using tmshaders::selflit::isSceneryGlass;
        const wchar_t* const warp = L"C:\\GD\\Techno2\\Media\\Shader\\TDiff_Spec_Nrm TLight CSpecSoft NoLightV PC3.Shader.Gbx";
        CHECK(isSceneryGlass(warp, L"C:\\GD\\Stadium\\Media\\Texture\\StadiumWarpGlassD.Texture.gbx; C:\\GD\\Stadium\\Media\\Texture\\StadiumWarpGlassS.Texture.gbx; "
                                   L"C:\\GD\\Techno2\\Media\\Texture\\FresnelSpecGlass.Texture.gbx"));
        CHECK(isSceneryGlass(kStadiumShader, L"C:\\GD\\Stadium\\Media\\Texture\\StadiumControlGlassD.Texture.gbx; C:\\GD\\Stadium\\Media\\Texture\\StadiumControlL.Texture.gbx"));
        // "Glass" only in a later texture (the Fresnel map every reflective material has): not glass.
        CHECK(!isSceneryGlass(warp, L"C:\\GD\\Stadium\\Media\\Texture\\StadiumWarpAuventD.Texture.gbx; C:\\GD\\Techno2\\Media\\Texture\\FresnelSpecGlass.Texture.gbx"));
        CHECK(!isSceneryGlass(L"C:\\GD\\Vehicles\\Media\\Shader\\SportCarGlassPC3.Shader.Gbx", L"C:\\GD\\Vehicles\\Media\\Texture\\SportCarGlass.Texture.gbx"));
        CHECK(!isSceneryGlass(warp, L"C:\\GD\\Vehicles\\Media\\Texture\\CarGlassD.Texture.gbx"));
        CHECK(!isSceneryGlass(L"C:\\GD\\Menu\\Media\\Shader\\Glass.Shader.Gbx", L"C:\\GD\\Menu\\Media\\Texture\\GlassD.Texture.gbx"));
        CHECK(!isSceneryGlass(warp, L""));
        CHECK(!isSceneryGlass(warp, nullptr));
    }

    {
        // The road-surface pad (capture 429): TurboRoulette's own shader only, not the decal pads.
        using tmshaders::selflit::padIsRoadSurface;
        CHECK(padIsRoadSurface(L"C:\\GD\\Techno2\\Media\\Shader\\TDiff_Spec_Nrm TLight CSpecSoft TurboRoulette PC3.Shader.Gbx"));
        CHECK(!padIsRoadSurface(kStadiumShader));
        CHECK(!padIsRoadSurface(L"C:\\GD\\TurboRoulette\\Media\\Shader\\TDiff PC3.Shader.Gbx")); // a folder does not count
        CHECK(!padIsRoadSurface(nullptr));
    }

    {
        // The game's clouds: the two shaders of Clouds2.Material in Stadium.pak (Nations and United Forever), as the
        // game names its files, copies of a material ("?12") included.
        using tmshaders::selflit::isGameClouds;
        CHECK(isGameClouds(L"<virtual>C:\\Program Files (x86)\\TmUnitedForever\\GameData\\Clouds\\Media\\Shader\\CloudsPC2.Shader.Gbx"));
        CHECK(isGameClouds(L"<virtual>C:\\Program Files (x86)\\TmNationsForever\\GameData\\Clouds\\Media\\Shader\\CloudsPC2.Shader.Gbx?12"));
        CHECK(isGameClouds(L"C:\\GD\\Clouds\\Media\\Shader\\Clouds.Shader.Gbx"));
        // The sky dome, Island's painted ring, the ground and glass with cloud shadows, a texture, the menu.
        CHECK(!isGameClouds(L"C:\\GD\\Sky\\Media\\Shader\\SkyDayPC2.Shader.Gbx"));
        CHECK(!isGameClouds(L"C:\\GD\\Island\\Media\\Shader\\IslandSkyPC1.Shader.Gbx"));
        CHECK(!isGameClouds(kStadiumShader));
        CHECK(!isGameClouds(L"C:\\GD\\Clouds\\Media\\Shader\\TDiff PC3.Shader.Gbx")); // a folder does not count
        CHECK(!isGameClouds(L"C:\\GD\\Stadium\\Media\\Moods\\Day\\Clouds.Texture.Gbx"));
        CHECK(!isGameClouds(L"C:\\GD\\Menu\\Media\\Shader\\Clouds.Shader.Gbx"));
        CHECK(!isGameClouds(L""));
        CHECK(!isGameClouds(nullptr));
    }

    if (g_failed) {
        std::printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    std::printf("selflittest: all checks passed\n");
    return 0;
}
