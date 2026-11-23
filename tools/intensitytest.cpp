// Tests Intensity (src/config.cpp, TMVS 2.0): Extreme is every built-in preset exactly as applyPreset
// makes it, High is that bit for bit apart from the space skies (black hole and Ring World become the
// starry night, no planet), Medium and Low only move the effects toward neutral (never past it, never
// the other way), and nothing outside the scaled list changes. Exit code 0 = all passed.
#include "config.h"
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace tmshaders;

static int g_failed = 0;
#define CHECK(...) \
    do { \
        if (!(__VA_ARGS__)) { \
            printf("FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); \
            g_failed++; \
        } \
    } while (0)

// The settings applyIntensity may change below High, with their neutral value.
struct Scaled {
    const char* key;
    float neutral;
};
static const Scaled kScaled[] = {
    {"GodRays", 0.0f},     {"VolumetricLight", 0.0f}, {"FogSunScatter", 0.0f}, {"SunGlow", 0.0f},    {"Bloom", 0.0f},
    {"HighlightBoost", 1.0f}, {"BorderGlow", 1.0f},   {"Reflections", 0.0f},   {"AutoExposure", 0.0f}, {"LensFlare", 0.0f},
    {"ChromaticAberration", 0.0f}, {"Vignette", 0.0f}, {"FilmGrain", 0.0f},    {"Contrast", 1.0f},   {"Saturation", 1.0f},
    {"Vibrance", 0.0f},    {"Lift", 0.0f},            {"FogDensity", 0.0f},    {"SkyEnhance", 0.0f}, {"Temperature", 0.0f},
    {"Tint", 0.0f},        {"SplitToning", 0.0f},     {"StarAmount", 1.0f},     {"SunLight", 0.0f},   {"AmbientTint", 0.0f},
    {"GlobalIllumination", 0.0f}, {"GameSunColor", 1.0f}, {"NeonLight", 0.0f},   {"VolumetricClouds", 0.0f},
};

static const Field* fieldOf(const char* key) {
    for (const Field& f : fields()) {
        if (!strcmp(f.key, key)) return &f;
    }
    return nullptr;
}

static float floatAt(const Settings& s, const Field& f) {
    float v;
    memcpy(&v, reinterpret_cast<const char*>(&s) + f.offset, sizeof(v));
    return v;
}

static size_t sizeOf(const Field& f) {
    return f.kind == Field::Bool ? sizeof(bool) : (f.kind == Field::Color ? 3 * sizeof(float) : sizeof(float));
}

static bool sameField(const Settings& a, const Settings& b, const Field& f) {
    return !memcmp(reinterpret_cast<const char*>(&a) + f.offset, reinterpret_cast<const char*>(&b) + f.offset, sizeOf(f));
}

int main() {
    // Every scaled key is a real Float field.
    for (const Scaled& k : kScaled) {
        const Field* f = fieldOf(k.key);
        CHECK(f != nullptr);
        if (f) CHECK(f->kind == Field::Float);
    }
    int spaceSkies = 0;
    for (int p = 0; p < static_cast<int>(Preset::Custom); p++) {
        Settings tuned;
        applyPreset(tuned, static_cast<Preset>(p));
        // Extreme: untouched, byte for byte.
        Settings extreme = tuned;
        applyIntensity(extreme, Intensity::Extreme);
        CHECK(!memcmp(&extreme, &tuned, sizeof(Settings)));
        // High: only the sky and the planet may differ, every other field byte for byte.
        Settings high = tuned;
        applyIntensity(high, Intensity::High);
        const bool space = tuned.skyMode == 3 || tuned.skyMode == 5;
        spaceSkies += space ? 1 : 0;
        CHECK(high.skyMode == (space ? 2 : tuned.skyMode));
        CHECK(high.planetSize == 0.0f);
        for (const Field& f : fields()) {
            if (!strcmp(f.key, "SkyMode") || !strcmp(f.key, "PlanetSize")) continue;
            if (!sameField(high, tuned, f)) {
                printf("FAIL %s: High changed %s\n", presetName(static_cast<Preset>(p)), f.key);
                g_failed++;
            }
        }
        // Medium and Low: the scaled keys move toward neutral, Low at least as far; the rest as at High.
        Settings medium = tuned, low = tuned;
        applyIntensity(medium, Intensity::Medium);
        applyIntensity(low, Intensity::Low);
        for (const Field& f : fields()) {
            const Scaled* scaled = nullptr;
            for (const Scaled& k : kScaled) {
                if (!strcmp(k.key, f.key)) scaled = &k;
            }
            if (!scaled) {
                if (!sameField(medium, high, f) || !sameField(low, high, f)) {
                    printf("FAIL %s: Medium/Low changed %s, which is not scaled\n", presetName(static_cast<Preset>(p)), f.key);
                    g_failed++;
                }
                continue;
            }
            const float t = floatAt(tuned, f) - scaled->neutral;
            const float m = floatAt(medium, f) - scaled->neutral;
            const float l = floatAt(low, f) - scaled->neutral;
            const bool ok = fabsf(m) <= fabsf(t) + 1e-6f && fabsf(l) <= fabsf(m) + 1e-6f && m * t >= 0.0f && l * t >= 0.0f;
            if (!ok) {
                printf("FAIL %s %s: tuned %.4f medium %.4f low %.4f (neutral %.2f)\n", presetName(static_cast<Preset>(p)), f.key, floatAt(tuned, f),
                       floatAt(medium, f), floatAt(low, f), scaled->neutral);
                g_failed++;
            }
        }
    }
    CHECK(spaceSkies >= 1); // Horizon's black hole at least
    // Vibrant at Medium, the numbers the docs give.
    {
        Settings v;
        applyPreset(v, Preset::Vibrant);
        applyIntensity(v, Intensity::Medium);
        CHECK(fabsf(v.godRays - 1.0f) < 1e-4f);
        CHECK(fabsf(v.reflections - 0.325f) < 1e-4f);
        CHECK(fabsf(v.autoExposure - 0.25f) < 1e-4f);
        CHECK(fabsf(v.fogDensity - 0.0375f) < 1e-4f);
    }
    // Out of range: nothing happens.
    {
        Settings a, b;
        applyPreset(a, Preset::Horizon);
        b = a;
        applyIntensity(b, static_cast<Intensity>(7));
        CHECK(!memcmp(&a, &b, sizeof(Settings)));
    }
    // The night preset of 2.0: a starry night, no space sky, at every level.
    {
        Settings n;
        applyPreset(n, Preset::Night);
        CHECK(n.skyMode == 2);
        CHECK(!strcmp(presetName(Preset::Night), "Night"));
    }
    printf(g_failed ? "%d FAILED\n" : "all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
