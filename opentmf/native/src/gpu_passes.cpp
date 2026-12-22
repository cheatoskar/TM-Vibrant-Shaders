#include "gpu_passes.h"

#include <cstring>

#include "cost.h"

namespace tmvs {
namespace {

// Every pass kKnobTable (autoquality.cpp) names; the last one is all the others, for the total.
const char* const kNames[] = {
    "Volumetric",  "ShadowHeight", "GI",        "GITemporal",      "OcclusionShadow", "Clouds",       "HeightSplat", "HeightMerge", "LightGridInit",
    "LightGridSweep", "Casters",   "Reflect",   "ClearWater",      "WaterSplash",     "TAA",          "FXAA",        "SmaaEdges",   "SmaaWeights",
    "SmaaBlend",   "Focus",        "DofBlur",   "Cinematic",       "RayMask",         "RayBlur",      "Sharpen",     "SpillDown",   "SpillDownEngine",
    "SpillBlur",   "SpillTemporal", "(others)",
};
constexpr int kCount = static_cast<int>(sizeof(kNames) / sizeof(kNames[0]));

// The pack's own passes (plugin.json) and OpenTMF's shadow maps of cars and blocks.
struct Alias {
    const char* host; // "name*": every name starting with it
    const char* tmvs;
};
const Alias kPack[] = {{"dof-focus*", "Focus"},         {"dof-*", "DofBlur"},      {"fxaa", "FXAA"},
                       {"smaa-edges", "SmaaEdges"},     {"smaa-weights", "SmaaWeights"}, {"smaa-blend", "SmaaBlend"},
                       {"sharpen", "Sharpen"}};
const Alias kHost[] = {{"casters-*", "Casters"}};

template <int N>
const char* alias(const Alias (&list)[N], const char* name) {
    for (const Alias& a : list) {
        const size_t n = std::strlen(a.host);
        if (a.host[n - 1] == '*' ? !std::strncmp(name, a.host, n - 1) : !std::strcmp(name, a.host)) return a.tmvs;
    }
    return "";
}

} // namespace

void GpuPasses::clear() {
    for (float& ms : m_ms) ms = 0.0f;
}

void GpuPasses::add(const char* hostName, float ms) {
    if (cost::groupOfPass(hostName) == -2 || !(ms > 0.0f)) return;
    const char* name = hostName + 5; // behind "tmvs/", "host/", "pack/"
    if (!std::strncmp(hostName, "pack/", 5)) {
        const char* pass = std::strchr(name, '/');
        name = pass ? alias(kPack, pass + 1) : "";
    } else if (!std::strncmp(hostName, "host/", 5)) {
        name = alias(kHost, name);
    }
    int i = 0;
    while (i < kCount - 1 && std::strcmp(kNames[i], name)) i++;
    m_ms[i] += ms;
}

PassTimes GpuPasses::times() const {
    static_assert(kCount <= kMax, "room for every pass");
    PassTimes t;
    t.count = kCount;
    t.names = kNames;
    t.ms = m_ms;
    return t;
}

} // namespace tmvs
