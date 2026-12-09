// LegacyMaterials test (src/legacymaterials.h): the 2006-engine games' materials told by their textures,
// as engine.cpp reads them from a shader (file names with folders, copy numbers, generic environment maps
// mixed in), and the pointer cache that keeps the answer once per shader and map.
// The texture lists below are the ones the games' Material.Gbx files reference (data/legacy-materials.csv)
// and, for the screens and glass, the ones my census of 2026-11-13 logged from the running games.
// Exit code 0 = all passed.
#include "legacymaterials.h"
#include <cstdio>
#include <string>
#include <vector>

using namespace tmshaders::legacymaterials;

namespace {

int g_failed = 0;

#define CHECK(cond)                                                \
    do {                                                           \
        if (!(cond)) {                                             \
            std::printf("FAILED line %d: %s\n", __LINE__, #cond); \
            g_failed++;                                            \
        }                                                          \
    } while (0)

constexpr int kEswc = 0, kSunrise = 1, kOriginal = 2;

// As engine.cpp: each texture's file as the game names it -> its key.
std::vector<std::string> keys(std::initializer_list<const wchar_t*> files) {
    std::vector<std::string> out;
    for (const wchar_t* f : files) out.push_back(textureKey(f));
    return out;
}

LegacyClass cls(int game, std::initializer_list<const wchar_t*> files) {
    return classify(game, keys(files)).cls;
}

void testKeys() {
    CHECK(textureKey(L"Texture\\StadiumGrass1.Texture.gbx") == "stadiumgrass1");
    CHECK(textureKey(L"Texture\\DefaultEnvCubic.Texture.gbx?70") == "defaultenvcubic");
    CHECK(textureKey(L"Day\\Clouds.Texture.Gbx") == "clouds");
    CHECK(textureKey(L"IslandGrass1Diffuse.Texture.gbx") == "islandgrass1diffuse");
    CHECK(textureKey(L"a/b/SpeedSand2.Texture.Gbx") == "speedsand2");
    CHECK(textureKey(L"").empty());
    CHECK(textureKey(static_cast<const wchar_t*>(nullptr)).empty());
    CHECK(textureKey("Texture\\AlpineSnow1.Texture.gbx") == "alpinesnow1");
    CHECK(genericTexture("defaultclouds"));
    CHECK(genericTexture("clouds"));
    CHECK(genericTexture("baywarpgrassblendingclouds"));
    CHECK(genericTexture("islandenvmappc0"));
    CHECK(genericTexture("seadudvpc2_4"));
    CHECK(!genericTexture("stadiumgrass1"));
    CHECK(!genericTexture("cloudsrenderocc")); // not the plain "clouds"
}

void testTable() {
    CHECK(tableSize(kEswc) > 50);
    CHECK(tableSize(kSunrise) > 200);
    CHECK(tableSize(kOriginal) > 80);
    CHECK(tableSize(7) == 0);
}

void testClasses() {
    // Stadium grass (ESWC): its four textures, with the occlusion map, with the cloud shadow the mood adds.
    CHECK(cls(kEswc, {L"Texture\\StadiumGrass1.Texture.gbx", L"Texture\\StadiumGrass2.Texture.gbx", L"Texture\\StadiumGrassMask.Texture.gbx",
                      L"Texture\\StadiumGrassStripe.Texture.Gbx"}) == LegacyClass::Grass);
    const Match occ = classify(kEswc, keys({L"Texture\\StadiumGrass1.Texture.gbx", L"Texture\\StadiumGrass2.Texture.gbx", L"Texture\\StadiumGrassMask.Texture.gbx",
                                            L"Texture\\StadiumGrassStripe.Texture.Gbx", L"Texture\\StadiumGrassO.Texture.gbx", L"Day\\Clouds.Texture.Gbx"}));
    CHECK(occ.cls == LegacyClass::Grass && occ.material && std::string(occ.material).rfind("StadiumGrassOcc", 0) == 0);
    // The census's screens and glass (UpdateAndRender, 2026-11-13): known, reflections kept.
    CHECK(cls(kEswc, {L"Advertising\\Ad8x1C.Texture.Gbx", L"Texture\\StadiumWarpScreenMask.Texture.gbx", L"Day\\Clouds.Texture.Gbx"}) == LegacyClass::Deco);
    CHECK(cls(kEswc, {L"Texture\\StadiumControlGlassD.Texture.gbx", L"Texture\\StadiumControlGlassS.Texture.gbx", L"Texture\\StadiumControlGlassN.Texture.gbx",
                      L"Texture\\StadiumControlO.Texture.gbx", L"Texture\\DefaultCubeReflectHardSpecA.Texture.gbx"}) == LegacyClass::Glass);
    // Not in the table (the grass blades' render texture, a menu): as without the setting.
    CHECK(cls(kEswc, {L"Texture\\RenderGrassVDep.Texture.Gbx"}) == LegacyClass::Unknown);
    // The detail grass's blades (VDep Fence: the render texture, the fence's own, its shade): grass, as
    // Forever's (my capture 436: as decoration they darkened the grass round the car).
    CHECK(cls(kEswc, {L"Texture\\RenderGrassVDep.Texture.Gbx", L"Texture\\StadiumGrassFenceD.Texture.gbx", L"Texture\\FenceShadeXZ.Texture.gbx"}) ==
          LegacyClass::Grass);
    CHECK(cls(kEswc, {L"Texture\\CardBgNations.Texture.gbx"}) == LegacyClass::Unknown);
    CHECK(cls(kEswc, {}) == LegacyClass::Unknown);
    CHECK(cls(kEswc, {L"(no file, class 09011000)"}) == LegacyClass::Unknown);
    // Only generic textures: unknown.
    CHECK(cls(kSunrise, {L"Texture\\DefaultEnvCubic.Texture.gbx", L"Day\\Clouds.Texture.Gbx"}) == LegacyClass::Unknown);

    // Sunrise. Island grass; the highway's transition over the same grass textures keeps its reflections.
    CHECK(cls(kSunrise, {L"Texture\\IslandGrass1Diffuse.Texture.gbx", L"Texture\\IslandGrass2Diffuse.Texture.gbx", L"Texture\\IslandGrassDiffuse.Texture.gbx",
                         L"Texture\\IslandFXBlendingClouds.Texture.gbx"}) == LegacyClass::Grass);
    CHECK(cls(kSunrise, {L"Texture\\IslandGrass1Diffuse.Texture.gbx", L"Texture\\IslandGrass2Diffuse.Texture.gbx", L"Texture\\IslandFXBlendingClouds.Texture.gbx",
                         L"Texture\\IslandHighWayDiffuse.Texture.gbx", L"Texture\\IslandGrassDiffuse.Texture.gbx"}) == LegacyClass::Transition);
    // Bay: the grass far out, its road (transition: kept), its cliff (rock).
    CHECK(cls(kSunrise, {L"Texture\\BayWarpGrass0.Texture.Gbx", L"Texture\\BayWarpGrass1.Texture.gbx", L"Texture\\BayWarpGrass2.Texture.gbx"}) == LegacyClass::Grass);
    CHECK(cls(kSunrise, {L"Texture\\BayWarpGrass0.Texture.Gbx", L"Texture\\BayWarpRoad.Texture.gbx", L"Texture\\BayWarpGrass1.Texture.gbx",
                         L"Texture\\BayWarpGrass2.Texture.gbx"}) == LegacyClass::Transition);
    CHECK(cls(kSunrise, {L"Texture\\BayWarpGrass0.Texture.Gbx", L"Texture\\BayWarpCliff.Texture.gbx", L"Texture\\BayWarpGrass1.Texture.gbx",
                         L"Texture\\BayWarpGrass2.Texture.gbx"}) == LegacyClass::Rock);
    // Coast dirt; its road transition kept.
    CHECK(cls(kSunrise, {L"Texture\\CoastDirt.Texture.gbx", L"Texture\\CoastDirt1.Texture.gbx", L"Texture\\CoastDirt2.Texture.gbx"}) == LegacyClass::Dirt);
    CHECK(cls(kSunrise, {L"Texture\\CoastDirt.Texture.gbx", L"Texture\\CoastRoad.Texture.gbx", L"Texture\\CoastDirt1.Texture.gbx",
                         L"Texture\\CoastDirt2.Texture.gbx"}) == LegacyClass::Transition);
    CHECK(cls(kSunrise, {L"Texture\\IslandBeach.Texture.gbx"}) == LegacyClass::Sand);
    // Each game has its own table: Stadium's grass is no Sunrise material.
    CHECK(cls(kSunrise, {L"Texture\\StadiumGrass1.Texture.gbx", L"Texture\\StadiumGrass2.Texture.gbx", L"Texture\\StadiumGrassMask.Texture.gbx",
                         L"Texture\\StadiumGrassStripe.Texture.Gbx"}) == LegacyClass::Unknown);

    // Original. Snow and its rocks, the ice road (kept), sand, the dirt road, the Rally grass.
    CHECK(cls(kOriginal, {L"Texture\\AlpineSnow1.Texture.gbx", L"Texture\\AlpineSnow2.Texture.gbx", L"Texture\\AlpineSnowBlendingClouds.Texture.gbx"}) ==
          LegacyClass::Snow);
    CHECK(cls(kOriginal, {L"Texture\\AlpineSnow1.Texture.gbx", L"Texture\\AlpineRocksDiffuse.Texture.gbx", L"Texture\\AlpineSnow2.Texture.gbx"}) == LegacyClass::Rock);
    CHECK(cls(kOriginal, {L"Texture\\AlpineIceDiffuse.Texture.gbx", L"Texture\\AlpineIceFresnelPC1.Texture.gbx"}) == LegacyClass::Ice);
    CHECK(cls(kOriginal, {L"Texture\\SpeedSand.Texture.gbx", L"Texture\\SpeedSand2.Texture.gbx"}) == LegacyClass::Sand);
    CHECK(cls(kOriginal, {L"Texture\\DirtyRoadDiffuse.Texture.gbx"}) == LegacyClass::DirtRoad);
    CHECK(cls(kOriginal, {L"Texture\\GrassHH1Diff.Texture.gbx", L"Texture\\GrassHH1Height.Texture.gbx"}) == LegacyClass::Grass);
    CHECK(cls(kOriginal, {L"Texture\\RallyRoadMediumDiffuse.Texture.gbx"}) == LegacyClass::Road);

    // Step 2, a shader binding fewer textures than its material (a lower quality): grass textures alone
    // still read as grass where only reflection-free materials use them...
    CHECK(cls(kOriginal, {L"Texture\\AlpineSnow1.Texture.gbx"}) == LegacyClass::Snow);
    CHECK(cls(kOriginal, {L"Texture\\SpeedSand2.Texture.gbx"}) == LegacyClass::Sand);
    // ...but not where a kept material shares them (Island's grass under the highway's transition), nor
    // with any texture the table doesn't know.
    CHECK(cls(kSunrise, {L"Texture\\IslandGrass1Diffuse.Texture.gbx"}) == LegacyClass::Unknown);
    CHECK(cls(kOriginal, {L"Texture\\AlpineSnow1.Texture.gbx", L"Texture\\SomethingNew.Texture.gbx"}) == LegacyClass::Unknown);

    // What reaches the stencil: the grass class 4 for all the ground (Forever's dirt class 7 would let puddles
    // form), everything else 0 (as without the setting).
    CHECK(stencilClass(LegacyClass::Grass) == 4);
    CHECK(stencilClass(LegacyClass::Dirt) == 4 && stencilClass(LegacyClass::Sand) == 4 && stencilClass(LegacyClass::Snow) == 4 &&
          stencilClass(LegacyClass::Rock) == 4 && stencilClass(LegacyClass::DirtRoad) == 4);
    for (LegacyClass c : {LegacyClass::Unknown, LegacyClass::Road, LegacyClass::Ice, LegacyClass::Glass, LegacyClass::Car,
                          LegacyClass::Transition, LegacyClass::Deco})
        CHECK(stencilClass(c) == 0 && !reflectionsOff(c));
    // 2.0: the sea is Forever's water class (5), so the water effects find it by its material.
    CHECK(stencilClass(LegacyClass::Water) == 5 && !reflectionsOff(LegacyClass::Water));
    // Sunrise's sea (Shader\SeaTransPC2_2, capture 169) and its car (Shader\SportCarSkinPC3), which no
    // Material.Gbx names.
    CHECK(cls(kSunrise, {L"Texture\\SeaDuDvPC2_2.Texture.Gbx", L"Texture\\SeaRenderRefraction.Texture.Gbx", L"Texture\\SeaRenderReflection.Texture.Gbx",
                         L"Texture\\SeaFresnel2dPC2.Texture.gbx"}) == LegacyClass::Water);
    CHECK(cls(kSunrise, {L"Day\\Clouds.Texture.Gbx", L"Texture\\SportCarSkin.Texture.gbx?97", L"Texture\\HemiSpecPC2.Texture.Gbx"}) == LegacyClass::Car);
}

// LegacyWetDirtRoads: the dirt road is Forever's dirt (7: no dry mirror, wet and puddles); the ground off
// the road stays dry (4); roads, transitions and what the table doesn't know stay as without the setting.
void testWetDirtRoads() {
    // Original's Rally: its dirt road, its grass, its paved road.
    const LegacyClass dirtRoad = cls(kOriginal, {L"Texture\\DirtyRoadDiffuse.Texture.gbx", L"Day\\Clouds.Texture.Gbx"});
    CHECK(dirtRoad == LegacyClass::DirtRoad);
    CHECK(stencilClass(dirtRoad, true) == 7);
    CHECK(stencilClass(dirtRoad, false) == 4);
    CHECK(stencilClass(dirtRoad) == 4); // the default: as phase 1
    const LegacyClass grass = cls(kOriginal, {L"Texture\\GrassHH1Diff.Texture.gbx", L"Texture\\GrassHH1Height.Texture.gbx"});
    CHECK(grass == LegacyClass::Grass && stencilClass(grass, true) == 4);
    CHECK(cls(kOriginal, {L"Texture\\RallyRoadMediumDiffuse.Texture.gbx"}) == LegacyClass::Road);
    // The rest of the ground stays dry with the switch on.
    for (LegacyClass c : {LegacyClass::Grass, LegacyClass::Dirt, LegacyClass::Sand, LegacyClass::Snow, LegacyClass::Rock})
        CHECK(stencilClass(c, true) == 4);
    // Road over grass (Sunrise Island's highway, marked uncertain): a road, wet and with puddles as before.
    const Match transition = classify(kSunrise, keys({L"Texture\\IslandGrass1Diffuse.Texture.gbx", L"Texture\\IslandGrass2Diffuse.Texture.gbx",
                                                      L"Texture\\IslandHighWayDiffuse.Texture.gbx", L"Texture\\IslandGrassDiffuse.Texture.gbx"}));
    CHECK(transition.cls == LegacyClass::Transition && transition.uncertain);
    CHECK(stencilClass(transition.cls, true) == stencilClass(LegacyClass::Road, true));
    CHECK(stencilClass(LegacyClass::Unknown, true) == 0 && stencilClass(LegacyClass::Road, true) == 0);
}

void testCache() {
    ShaderCache<unsigned char> cache;
    int a = 0, b = 0, fid1 = 0, fid2 = 0, list1 = 0, list2 = 0;
    const Stamp s1{&fid1, &list1}, s2{&fid2, &list2};
    // First look: a miss, then the answer holds for every draw of the map.
    CHECK(cache.find(&a, s1, 1) == nullptr);
    cache.put(&a, s1, 4);
    for (int i = 0; i < 1000; i++) {
        const unsigned char* v = cache.find(&a, s1, 1);
        CHECK(v && *v == 4);
    }
    CHECK(cache.hits() == 1000 && cache.misses() == 1);
    CHECK(cache.find(&b, s1, 1) == nullptr);
    // The same address with another stamp (a freed shader's memory reused): looked up again.
    CHECK(cache.find(&a, s2, 1) == nullptr);
    cache.put(&a, s2, 0);
    CHECK(cache.find(&a, s2, 1) && *cache.find(&a, s2, 1) == 0);
    // A stamp that keeps changing: after kMaxRelooks looks the answer stays (no endless string reads).
    for (int i = 0; i < ShaderCache<unsigned char>::kMaxRelooks; i++) cache.put(&a, i % 2 ? s1 : s2, 7);
    const Stamp s3{&b, &a};
    CHECK(cache.find(&a, s3, 1) && *cache.find(&a, s3, 1) == 7);
    // A new map (or the menu): everything goes.
    CHECK(cache.size() > 0);
    CHECK(cache.find(&a, s2, 2) == nullptr);
    CHECK(cache.size() == 0);
}

// ShadeVisualForCurrentPass with a pass shader of the engine's in the material's place: the tree's shader
// names the material only when the pass shader tells nothing itself.
void testDelayedChoice() {
    const unsigned char other = 0, grass = stencilClass(LegacyClass::Grass);
    CHECK(useTreeShader(other, grass));                  // pass shader unknown, the tree's is grass: grass
    CHECK(!useTreeShader(grass, other));                 // its own class wins
    CHECK(!useTreeShader(grass, grass));
    CHECK(!useTreeShader(other, other));                 // nothing known either way: as before
    CHECK(!useTreeShader(stencilClass(LegacyClass::Rock), grass));
}

// The minimap's look by the shader's name (the names from my ESWC log 2026-12-09, lower case).
void testShaderNameLook() {
    const ShaderNameLook grass = shaderNameLook(L"pdiff pdiff pa tocc px2 grass pc3.shader.gbx?55");
    CHECK(grass.projected && !grass.cutout && grass.grass);
    const ShaderNameLook grass2 = shaderNameLook(L"pdiff pdiff pa px2 grass2 pc3.shader.gbx");
    CHECK(grass2.projected && grass2.grass);
    const ShaderNameLook road = shaderNameLook(L"tdiff_spec_nrm tocc cspecsoft pc3.shader.gbx?63");
    CHECK(!road.projected && !road.cutout && !road.grass);
    const ShaderNameLook blades = shaderNameLook(L"vdep fence pc3.shader.gbx");
    CHECK(blades.cutout && !blades.projected);
}

} // namespace

int main() {
    testKeys();
    testTable();
    testClasses();
    testCache();
    testDelayedChoice();
    testWetDirtRoads();
    testShaderNameLook();
    if (g_failed) {
        std::printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    std::printf("legacy materials: all checks passed (tables: ESWC %d, Sunrise %d, Original %d materials)\n", tableSize(kEswc), tableSize(kSunrise),
                tableSize(kOriginal));
    return 0;
}
