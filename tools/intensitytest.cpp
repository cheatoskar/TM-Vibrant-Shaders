// Tests Intensity (src/config.cpp, TMVS 2.0): Extreme is every day preset exactly as applyPreset makes
// it (Horror but for its lamps, fog and exposure, see below), the night presets (Neon, Horizon, Aurora, Night) at Extreme a real night (full night depth, the
// headlights on) with nothing else changed but the few values named below; no space sky (black hole,
// Ring World, planet) below Extreme; every preset changes from level to level; the weather and the
// aurora grow with the level. Exit code 0 = all passed.
#include "config.h"
#include "pipeline.h"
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

static size_t sizeOf(const Field& f) {
    return f.kind == Field::Bool ? sizeof(bool) : (f.kind == Field::Color ? 3 * sizeof(float) : sizeof(float));
}

static bool sameField(const Settings& a, const Settings& b, const Field& f) {
    return !memcmp(reinterpret_cast<const char*>(&a) + f.offset, reinterpret_cast<const char*>(&b) + f.offset, sizeOf(f));
}

static int differing(const Settings& a, const Settings& b) {
    int n = 0;
    for (const Field& f : fields()) n += sameField(a, b, f) ? 0 : 1;
    return n;
}

static Settings at(Preset p, Intensity level) {
    Settings s;
    applyPreset(s, p);
    applyIntensity(s, p, level);
    return s;
}

static bool nightPreset(Preset p) {
    return p == Preset::Neon || p == Preset::Horizon || p == Preset::Aurora || p == Preset::Night;
}

int main() {
    // Extreme may change these on the night presets, nothing else.
    static const char* const kNightExtreme[] = {"SkyNight", "NightDepth", "CarHeadlights", "CarHeadlightRange", "CarHeadlightBeam",
                                                "Exposure", "SkyBrightness", "StarAmount", "SkyEffectSize", "Floodlights"};
    for (int i = 0; i < static_cast<int>(Preset::Custom); i++) {
        const Preset p = static_cast<Preset>(i);
        const char* name = presetName(p);
        Settings tuned;
        applyPreset(tuned, p);
        const Settings levels[4] = {at(p, Intensity::Low), at(p, Intensity::Medium), at(p, Intensity::High), at(p, Intensity::Extreme)};
        // Extreme.
        if (p == Preset::Horror) {
            // Extreme's lamps, fog and exposure come on top of applyPreset (the base of the map tags, which stays).
            static const char* const kHorrorExtreme[] = {"Floodlights", "BorderGlow", "LampHaze", "FogDensity", "HazeDistance",
                                                        "FogHeightFalloff", "CarHeadlights", "CarHeadlightBeam", "SkyBrightness", "Exposure"};
            CHECK(tuned.floodlights == 0.0f && tuned.borderGlow == 0.0f && tuned.lampHaze == 0.0f && tuned.fogDensity == 5.0f &&
                  tuned.hazeDistance == 0.6f && tuned.fogHeightFalloff == 0.4f && tuned.carHeadlights == 1.0f && tuned.carHeadlightBeam == 0.5f &&
                  tuned.skyBrightness == 0.25f && tuned.exposure == -0.4f);
            for (const Field& f : fields()) {
                bool allowed = false;
                for (const char* k : kHorrorExtreme) allowed = allowed || !strcmp(k, f.key);
                if (!allowed && !sameField(levels[3], tuned, f)) {
                    printf("FAIL %s: Extreme changed %s\n", name, f.key);
                    g_failed++;
                }
            }
            // Darker and foggier from level to level, the lamps never off.
            for (int l = 0; l < 3; l++) {
                CHECK(levels[l].floodlights > levels[l + 1].floodlights && levels[l].borderGlow > levels[l + 1].borderGlow);
                CHECK(levels[l].fogDensity < levels[l + 1].fogDensity && levels[l].hazeDistance > levels[l + 1].hazeDistance);
                CHECK(levels[l].exposure > levels[l + 1].exposure && levels[l].skyNight < levels[l + 1].skyNight);
            }
            CHECK(levels[3].floodlights > 0.0f && levels[3].borderGlow > 0.0f);
        } else if (!nightPreset(p)) {
            CHECK(!memcmp(&levels[3], &tuned, sizeof(Settings)));
        } else {
            CHECK(levels[3].nightDepth == 1.0f && levels[3].carHeadlights == 1.0f);
            for (const Field& f : fields()) {
                bool allowed = false;
                for (const char* k : kNightExtreme) allowed = allowed || !strcmp(k, f.key);
                if (!allowed && !sameField(levels[3], tuned, f)) {
                    printf("FAIL %s: Extreme changed %s\n", name, f.key);
                    g_failed++;
                }
            }
        }
        // No space sky below Extreme, and every level differs visibly from the next (several settings).
        for (int l = 0; l < 3; l++) {
            CHECK(levels[l].skyMode != 3 && levels[l].skyMode != 5 && levels[l].planetSize == 0.0f);
            const int n = differing(levels[l], levels[l + 1]);
            if (n < 3) {
                printf("FAIL %s: level %d and %d differ in %d settings only\n", name, l, l + 1, n);
                g_failed++;
            }
        }
        // The night presets get darker toward Extreme; only Extreme has the headlights on.
        if (nightPreset(p)) {
            CHECK(levels[0].nightDepth < levels[1].nightDepth && levels[1].nightDepth < levels[2].nightDepth && levels[2].nightDepth < 1.0f);
            CHECK(levels[0].carHeadlights == 0.0f && levels[2].carHeadlights == 0.0f);
        }
    }
    // The weather grows with the level.
    {
        const Preset weather[] = {Preset::RainyDay, Preset::Storm};
        for (Preset p : weather) {
            CHECK(at(p, Intensity::Low).rain < at(p, Intensity::Medium).rain && at(p, Intensity::Medium).rain < at(p, Intensity::High).rain &&
                  at(p, Intensity::High).rain <= at(p, Intensity::Extreme).rain);
            CHECK(at(p, Intensity::Low).wetness < at(p, Intensity::Extreme).wetness);
        }
        CHECK(at(Preset::Snowstorm, Intensity::Low).snow < at(Preset::Snowstorm, Intensity::High).snow &&
              at(Preset::Snowstorm, Intensity::High).snow < at(Preset::Snowstorm, Intensity::Extreme).snow);
        CHECK(at(Preset::Storm, Intensity::Low).lightning < at(Preset::Storm, Intensity::Extreme).lightning);
        // The storm's haze too (ManiaPlanet's Storm is thicker at Extreme: its levels lead up to it).
        CHECK(at(Preset::Storm, Intensity::Low).fogDensity < at(Preset::Storm, Intensity::Medium).fogDensity &&
              at(Preset::Storm, Intensity::Medium).fogDensity < at(Preset::Storm, Intensity::High).fogDensity &&
              at(Preset::Storm, Intensity::High).fogDensity < at(Preset::Storm, Intensity::Extreme).fogDensity);
        CHECK(at(Preset::Aurora, Intensity::Low).skyEffectSize < at(Preset::Aurora, Intensity::Medium).skyEffectSize &&
              at(Preset::Aurora, Intensity::High).skyEffectSize < at(Preset::Aurora, Intensity::Extreme).skyEffectSize);
    }
    // Vibrant: shafts and reflections grow with the level.
    CHECK(at(Preset::Vibrant, Intensity::Low).godRays < at(Preset::Vibrant, Intensity::Medium).godRays &&
          at(Preset::Vibrant, Intensity::High).godRays < at(Preset::Vibrant, Intensity::Extreme).godRays);
    // Out of range: nothing happens.
    {
        Settings a, b;
        applyPreset(a, Preset::Horizon);
        b = a;
        applyIntensity(b, Preset::Horizon, static_cast<Intensity>(7));
        CHECK(!memcmp(&a, &b, sizeof(Settings)));
        applyIntensity(b, Preset::Custom, Intensity::Low);
        CHECK(!memcmp(&a, &b, sizeof(Settings)));
    }
    // Machine settings survive a preset (my 1.5x block detail was gone after every start, 2026-12-01).
    {
        Settings m;
        m.blockDetail = 1;
        m.viewDistance = 2;
        m.roadSheenFix = 0;
        m.msaaSamples = 8;
        applyPreset(m, Preset::Realistic);
        CHECK(m.blockDetail == 1 && m.viewDistance == 2 && m.roadSheenFix == 0 && m.msaaSamples == 8);
    }
    // The game's cloud sprites go with every look that draws its own sky or clouds, and with no other.
    for (int p = 0; p < static_cast<int>(Preset::Count); p++) {
        for (int l = 0; l < static_cast<int>(Intensity::Count); l++) {
            const Preset preset = static_cast<Preset>(p);
            const Settings s = at(preset, static_cast<Intensity>(l));
            const bool own = preset == Preset::GoldenHour || preset == Preset::Horror || nightPreset(preset) || preset == Preset::RainyDay ||
                             preset == Preset::Storm || preset == Preset::Snowstorm || ((preset == Preset::Vibrant || preset == Preset::Realistic) && l > 0);
            if (Pipeline::replacesGameClouds(s) != own) printf("game clouds: preset %d level %d\n", p, l);
            CHECK(Pipeline::replacesGameClouds(s) == own);
            Settings kept = s;
            kept.gameSkyClouds = true;
            CHECK(!Pipeline::replacesGameClouds(kept));
        }
    }
    printf(g_failed ? "%d FAILED\n" : "all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
