#include "cost.h"

#include <cstring>

namespace cost {

const char* const kLabels[kGroups] = {
    "Depth & normals", "AO & sun shadows", "Long-range shadows / rain map", "Volumetric light", "Bounce light (GI)", "Neon trail", "Custom sky",
    "Volumetric clouds", "Reflections", "Neon light", "Lamp glare and haze", "Lighting, grass, weather, fog", "Rain and snow particles",
    "Clear water", "Depth of field, motion blur", "Light shafts", "Bloom", "Exposure, colour grading", "Anti-aliasing", "Sharpening",
};

namespace {

struct Name {
    const char* name; // "Name*": every name starting with Name
    int group;
};

bool matches(const char* name, const char* pattern) {
    const size_t n = std::strlen(pattern);
    return pattern[n - 1] == '*' ? !std::strncmp(name, pattern, n - 1) : !std::strcmp(name, pattern);
}

template <int N>
int find(const Name (&names)[N], const char* name) {
    for (const Name& n : names) {
        if (matches(name, n.name)) return n.group;
    }
    return -1;
}

// menu.cpp:85. OpenTMF's own label for the sky's mirror map is "sky-env", for the shadow maps of cars "casters-...".
const Name kPasses[] = {
    {"LinearDepth", 0}, {"Prepare*", 0}, {"DownsampleND", 0}, {"OcclusionShadow", 1}, {"BilateralBlur", 1}, {"HeightSplat", 2},
    {"HeightMerge", 2}, {"LightGrid*", 2}, {"Casters", 2}, {"casters-*", 2}, {"ShadowHeight", 3}, {"Volumetric", 3}, {"GI", 4},
    {"GITemporal", 4}, {"TrailPoint", 5}, {"Trail", 5}, {"Sky*", 6}, {"sky-env", 6}, {"AuroraHalf", 6}, {"Clouds", 7}, {"Reflect", 8},
    {"Spill*", 9}, {"Lamp*", 10}, {"Lighting*", 11}, {"RainDrop", 12}, {"RainSplash", 12}, {"SnowFlake", 12}, {"WaterSplash", 12},
    {"ClearWater", 13}, {"Focus", 14}, {"DofBlur", 14}, {"Cinematic", 14}, {"RayMask", 15}, {"RayBlur", 15}, {"BloomDown", 16},
    {"BloomUp", 16}, {"Luminance", 17}, {"Adapt", 17}, {"Final", 17}, {"FXAA", 18}, {"Smaa*", 18}, {"TAA*", 18}, {"Sharpen", 19}, {"Copy", 19},
};
// The pack's passes (plugin.json).
const Name kPackPasses[] = {
    {"dof-*", 14}, {"bloom-*", 16}, {"exposure-*", 17}, {"final", 17}, {"display", 17}, {"fxaa", 18}, {"smaa-*", 18}, {"sharpen", 19},
};
// menu.cpp:127, the first match counts.
const Name kSettings[] = {
    {"AOStrength", 1}, {"AORadius", 1}, {"ShadowStrength", 1}, {"ShadowLength", 1}, {"LongShadow*", 2}, {"VolumetricLight", 3},
    {"GlobalIllumination", 4}, {"NeonTrail", 5}, {"Trail*", 5}, {"SkyMode", 6}, {"CloudAmount", 6}, {"Star*", 6}, {"Planet*", 6},
    {"BlackHole*", 6}, {"SkyEffectSize", 6}, {"AuroraSpeed", 6}, {"VolumetricClouds", 7}, {"Cloud*", 7}, {"Reflection*", 8},
    {"NeonLight", 9}, {"Floodlights", 10}, {"Lamp*", 10}, {"CarHeadlight*", 11}, {"Fog*", 11}, {"Haze*", 11}, {"Wetness", 11},
    {"Puddles", 11}, {"SnowCover", 11}, {"GrassDetail", 11}, {"Rain", 12}, {"Snow", 12}, {"WaterSplash", 12}, {"Water*", 13},
    {"MotionBlur", 14}, {"DepthOfField", 14}, {"FocusDistance", 14}, {"BokehSize", 14}, {"DofAutofocus", 14}, {"GodRay*", 15},
    {"Bloom*", 16}, {"Exposure", 17}, {"Contrast", 17}, {"Saturation", 17}, {"Vibrance", 17}, {"AntiAliasing", 18}, {"MSAASamples", 18},
    {"TextureFiltering", 18}, {"RoadShimmerFix", 18}, {"RoadSheenFix", 18}, {"Sharpen", 19},
};

} // namespace

int groupOfPass(const char* hostName) {
    if (!hostName) return -2;
    if (!std::strncmp(hostName, "tmvs/", 5)) return find(kPasses, hostName + 5);
    if (!std::strncmp(hostName, "host/", 5)) return find(kPasses, hostName + 5);
    if (!std::strncmp(hostName, "pack/", 5)) {
        const char* pass = std::strchr(hostName + 5, '/');
        return pass ? find(kPackPasses, pass + 1) : -1;
    }
    return -2; // scene/...: the game's own picture
}

void add(Times& times, const char* hostName, float ms) {
    const int group = groupOfPass(hostName);
    if (group == -2 || !(ms > 0.0f)) return;
    times.total += ms;
    if (group >= 0) times.group[group] += ms;
}

int groupOfSetting(const char* key) { return key && *key ? find(kSettings, key) : -1; }

} // namespace cost
