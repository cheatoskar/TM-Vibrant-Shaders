// tools/aqtest.cpp for the port, and the order, the waits and the paths with GPU times.
// Tests auto quality's grace (src/autoquality.cpp) on synthetic frame sequences: a map's slow
// first seconds, a hitch and a pause decide no cut; a lasting slow frame rate still does.
// Without GPU timings (a GPU without timestamps): one effect per decision. Exit code 0 = all passed.
#include "autoquality.h"
#include "gpu_passes.h"
#include "plugin_log.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace tmvs;

static int g_failed = 0;
#define CHECK(...) \
    do { \
        if (!(__VA_ARGS__)) { \
            printf("FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); \
            g_failed++; \
        } \
    } while (0)

static PassTimes g_noTimes; // every pass 0 ms
static std::vector<std::string> g_log;

struct Run {
    AutoQuality aq;
    PassTimes times = g_noTimes;
    Look s = defaultLook();
    double t = 0.0;
    double firstCut = -1.0;
    Run() { s[F_TargetFPS] = 109.0f; }
    // Frames at fps for seconds (gameplay = a race is shaded).
    void frames(double fps, double seconds, bool gameplay = true) {
        const double end = t + seconds;
        while (t < end) {
            t += 1.0 / fps;
            aq.onFrame(t, gameplay, times, s, true);
            if (firstCut < 0.0 && aq.reducedCount() > 0) firstCut = t;
        }
    }
    void pause(double seconds) { t += seconds; }
};

int main() {
    setLogSink([](const char* line) { g_log.push_back(line); });
    pluginLog("%s", "log");
    CHECK(g_log.size() == 1 && g_log[0] == "log");
    // My map start (16:58:55 - 16:59:07): menus, the map's first 3D frame, a hitch at
    // 8 s, 76 FPS until 13 s, then the GPU's real 120 FPS. Before: cut at the 8 s grace's end.
    {
        Run r;
        r.frames(60.0, 5.0, false);
        r.frames(76.0, 8.0);
        r.pause(0.28);
        r.frames(76.0, 5.0);
        r.frames(120.0, 60.0);
        printf("map start dip: first cut at %.1f s (none = -1)\n", r.firstCut);
        CHECK(r.firstCut < 0.0);
    }
    // A GPU that is slow for good still gets its cut, once the grace (20 s) and a window are over.
    {
        Run r;
        r.frames(76.0, 60.0);
        printf("lasting 76 FPS: first cut at %.1f s\n", r.firstCut);
        CHECK(r.firstCut >= 22.0 && r.firstCut < 26.0);
    }
    // Mid-race: a hitch (0.5 s) holds decisions 4 s, then a fresh 2 s window.
    {
        Run r;
        r.frames(120.0, 40.0);
        r.pause(0.5);
        const double hitch = r.t;
        r.frames(76.0, 3.9);
        r.frames(120.0, 30.0);
        printf("hitch, 3.9 s at 76 FPS: first cut at %.1f s\n", r.firstCut);
        CHECK(r.firstCut < 0.0);
        Run q;
        q.frames(120.0, 40.0);
        q.pause(0.5);
        q.frames(76.0, 20.0);
        printf("hitch, then 76 FPS: first cut %.1f s after it\n", q.firstCut - hitch);
        CHECK(q.firstCut - hitch >= 6.0 && q.firstCut - hitch < 9.0);
    }
    // Photo mode / alt-tab / device reset: frames stop for seconds, 20 s grace after.
    {
        Run r;
        r.frames(120.0, 40.0);
        r.pause(25.0);
        const double back = r.t;
        r.frames(76.0, 18.0);
        r.frames(120.0, 30.0);
        printf("pause, 18 s at 76 FPS: first cut at %.1f s (none = -1)\n", r.firstCut < 0.0 ? -1.0 : r.firstCut - back);
        CHECK(r.firstCut < 0.0);
    }
    // Everything on: the reductions only in the copy, one effect per decision in kCutOrder, at least 3 s apart, never the
    // light shafts, the long shadows and the neon light.
    {
        Run r;
        r.s[F_TargetFPS] = 60.0f;
        const FieldId on[] = {F_VolumetricLight, F_GlobalIllumination, F_LongShadows, F_Reflections, F_GrassDetail, F_VolumetricClouds,
                              F_DepthOfField,    F_MotionBlur,         F_GodRays,     F_LensFlare,   F_Sharpen,     F_NeonLight,
                              F_TAA,             F_FXAA};
        for (FieldId f : on) r.s[f] = 1.0f;
        r.s[F_Quality] = 2.0f;
        r.s[F_BokehSize] = 12.0f;
        const Look before = r.s;
        std::vector<double> cuts;
        std::vector<std::string> added;
        std::string last;
        for (int i = 0; i < 40 * 120; i++) {
            const int n = r.aq.reducedCount();
            r.frames(40.0, 1.0 / 40.0 - 1e-6);
            if (r.aq.reducedCount() == n) continue;
            CHECK(r.aq.reducedCount() == n + 1);
            cuts.push_back(r.t);
        }
        printf("40 FPS, target 60: %d cuts, off: %s\n", static_cast<int>(cuts.size()), r.aq.summary());
        CHECK(cuts.size() == 10 && cuts[0] >= 20.0);
        for (size_t i = 1; i < cuts.size(); i++) CHECK(cuts[i] - cuts[i - 1] >= 2.99);
        CHECK(!memcmp(&before, &r.s, sizeof(before))); // the settings themselves
        Look c = r.s;
        r.aq.apply(c);
        for (FieldId f : {F_VolumetricLight, F_GlobalIllumination, F_Reflections, F_GrassDetail, F_VolumetricClouds, F_DepthOfField, F_MotionBlur,
                          F_LensFlare, F_Sharpen, F_TAA, F_FXAA, F_Quality})
            CHECK(c[f] == 0.0f);
        CHECK(c[F_LongShadows] == 1.0f && c[F_GodRays] == 1.0f && c[F_NeonLight] == 1.0f && c[F_BokehSize] == 8.0f);
        // Back at 120 FPS: one at a time after three calm windows (the first of them already running).
        const double calm = r.t;
        double firstBack = -1.0;
        for (int i = 0; i < 120 * 120; i++) {
            const int n = r.aq.reducedCount();
            r.frames(120.0, 1.0 / 120.0 - 1e-6);
            if (r.aq.reducedCount() == n) continue;
            CHECK(r.aq.reducedCount() == n - 1);
            if (firstBack < 0.0) firstBack = r.t - calm;
        }
        printf("120 FPS: first effect back after %.1f s, %d still off\n", firstBack, r.aq.reducedCount());
        CHECK(firstBack > 4.0 && firstBack < 9.0 && r.aq.reducedCount() == 0);
        // Too slow again within 60 s of coming back: stays off 300 s.
        g_log.clear();
        r.frames(40.0, 6.0);
        CHECK(r.aq.reducedCount() >= 1);
        bool blocked = false;
        for (const std::string& line : g_log) blocked = blocked || line.find("stays off for 300 s") != std::string::npos;
        CHECK(blocked);
        const int off = r.aq.reducedCount();
        r.frames(120.0, 200.0);
        CHECK(r.aq.reducedCount() >= 1 && r.aq.reducedCount() <= off);
        r.frames(120.0, 200.0);
        CHECK(r.aq.reducedCount() == 0);
        // Turned off in the menu, or Effects off: nothing stays reduced.
        r.frames(40.0, 30.0);
        CHECK(r.aq.reducedCount() > 0);
        r.s[F_AutoQuality] = 0.0f;
        r.frames(40.0, 0.1);
        CHECK(r.aq.reducedCount() == 0);
        r.s[F_AutoQuality] = 1.0f;
        r.frames(40.0, 40.0);
        CHECK(r.aq.reducedCount() > 0);
        r.aq.onFrame(r.t + 0.025, true, r.times, r.s, false);
        CHECK(r.aq.reducedCount() == 0);
    }
    // Menus: no scene, no cut.
    {
        Run r;
        r.frames(30.0, 60.0, false);
        CHECK(r.firstCut < 0.0);
    }
    // With GPU times per pass (none from OpenTMF yet).
    {
        static const char* const kNames[] = {"OcclusionShadow", "GI", "Reflect", "FXAA"};
        static const float kMs[] = {4.0f, 2.0f, 6.0f, 0.3f};
        Run r;
        r.times.count = 4, r.times.names = kNames, r.times.ms = kMs;
        r.s[F_TargetFPS] = 60.0f;
        for (FieldId f : {F_GlobalIllumination, F_Reflections, F_FXAA}) r.s[f] = 1.0f;
        r.frames(50.0, 24.0); // 20 ms, 3.8 ms missing: the reflections alone win it
        printf("50 FPS, timed: off: %s\n", r.aq.summary());
        CHECK(r.aq.reducedCount() == 1 && !strcmp(r.aq.summary(), "reflections, grass detail, water"));
        r.frames(50.0, 6.0); // it won nothing: the game limits, back on, no cut for 90 s
        CHECK(r.aq.reducedCount() == 0);
        r.frames(50.0, 80.0);
        CHECK(r.aq.reducedCount() == 0);
        // The effects a small part of a slow frame: nothing turned off.
        static const float kSmall[] = {1.0f, 1.0f, 1.0f, 0.3f};
        Run q;
        q.times = r.times;
        q.times.ms = kSmall;
        q.s = r.s;
        q.frames(40.0, 60.0);
        CHECK(q.firstCut < 0.0);
    }
    // OpenTMF's pass names.
    {
        GpuPasses g;
        g.add("scene/opaque", 9.0f);
        g.add("tmvs/GI", 1.0f);
        g.add("tmvs/GITemporal", 0.5f);
        g.add("tmvs/LinearDepth", 0.25f);
        g.add("host/casters-near", 0.5f);
        g.add("host/casters-far", 0.25f);
        g.add("host/depth copy", 0.125f);
        g.add("pack/tmvs-look/fxaa", 0.5f);
        g.add("pack/tmvs-look/dof-focus-store", 0.125f);
        g.add("pack/tmvs-look/dof-blur", 1.0f);
        g.add("pack/tmvs-look/dof-composite", 0.25f);
        g.add("pack/tmvs-look/smaa-weights", 0.5f);
        g.add("pack/tmvs-look/final", 0.5f);
        g.add("else", 1.0f);
        g.add(nullptr, 1.0f);
        const PassTimes p = g.times();
        const auto ms = [&](const char* name) {
            for (int i = 0; i < p.passCount(); i++) {
                if (!strcmp(p.passName(i), name)) return p.passTime(i);
            }
            return -1.0f;
        };
        CHECK(ms("GI") == 1.0f && ms("GITemporal") == 0.5f && ms("Casters") == 0.75f && ms("FXAA") == 0.5f);
        CHECK(ms("Focus") == 0.125f && ms("DofBlur") == 1.25f && ms("SmaaWeights") == 0.5f && ms("Reflect") == 0.0f);
        CHECK(p.totalTime() == 5.5f); // without the game's scene
        g.clear();
        CHECK(g.times().totalTime() == 0.0f);
    }
    printf(g_failed ? "%d FAILED\n" : "all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
