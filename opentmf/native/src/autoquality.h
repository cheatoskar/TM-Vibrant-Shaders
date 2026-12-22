#pragma once
#include "tmvs_model.h"

namespace tmvs {

// The GPU time of each pass, by TMVS' pass names (src/pipeline.h passCount, passName, passTime, totalTime), from
// OpenTMF's gpu_times (gpu_passes.h). All 0 on a GPU without timestamps: auto quality then turns off one effect per
// decision, as TMVS does there.
struct PassTimes {
    int count = 0;
    const char* const* names = nullptr;
    const float* ms = nullptr;
    int passCount() const { return count; }
    const char* passName(int p) const { return names[p]; }
    float passTime(int p) const { return ms[p]; }
    float totalTime() const {
        float sum = 0.0f;
        for (int p = 0; p < count; p++) sum += ms[p];
        return sum;
    }
};

// src/autoquality.h, the same class on the menu's Look.
// Adapts the effects to the GPU so the target FPS holds. The pipeline measures every pass
// on the GPU; when the frame is too slow, auto quality works out how many milliseconds are
// missing and turns off just enough effects - the ones that cost the most for the least
// look first - to win them back, all in one step (never the light shafts or the neon light,
// nothing when even all of it couldn't reach the target). With time to spare for a few
// windows in a row it brings them back, one at a time, when the measured cost fits; each
// stays off a while, and one that comes back and is too slow again stays off longer (no
// loop of effects popping off and on). Your settings and presets stay as they are:
// the reductions only go into the copy that is rendered.
class AutoQuality {
public:
    // Once per presented frame. gameplay = a 3D scene was shaded this frame.
    void onFrame(double now, bool gameplay, const PassTimes& pipeline, const Look& settings, bool enabled);
    // Writes the current reductions into a copy of the settings.
    void apply(Look& s) const;
    // Photo mode: apply() leaves the settings whole, the reductions stay for after it (TMVS does not call it, plugin.cpp:6212).
    void setPhoto(bool on) { m_photo = on; }

    float fps() const { return m_fps; }
    float pipelineMs() const { return m_pipelineMs; }
    int reducedCount() const { return m_reducedCount; }
    // "your settings", or the effects that are off right now ("volumetric light, GI").
    const char* summary() const;

    static constexpr int kKnobs = 13;

private:
    bool isReduced(int knob) const { return m_reduced[knob]; }
    void measure(const PassTimes& pipeline);
    void reduce(int knob, double now);
    void restore(int knob, double now);
    // No decisions until now + seconds (a longer grace already running stays).
    void startGrace(double now, double seconds, const char* reason);

    bool m_photo = false;
    bool m_reduced[kKnobs] = {};
    int m_order[kKnobs] = {};      // knobs in the order they were turned off (a stack)
    int m_reducedCount = 0;
    float m_cost[kKnobs] = {};     // measured ms while the knob was on
    double m_blockUntil[kKnobs] = {}; // brought back and too slow again: leave it off a while
    double m_restoredAt[kKnobs] = {};
    double m_cutAt[kKnobs] = {};   // when each knob was last turned off (it stays off a while)
    int m_passes[kKnobs][8] = {};  // pass indices per knob (-1 = none), looked up by name: the shared, then the whole ones
    bool m_passesKnown = false;

    double m_windowStart = -1.0;
    double m_lastFrame = -1.0;
    double m_lastChange = -100.0;
    int m_frames = 0;
    double m_frameTime = 0.0;
    int m_gameplayFrames = 0;
    double m_pipelineSum = 0.0;
    float m_fps = 0.0f;
    float m_pipelineMs = 0.0f;
    // The last cut: what it should have won. Winning far less means the GPU effects aren't
    // the limit (the game or the CPU, vsync): undo it and stop cutting for a while.
    int m_lastCut[kKnobs] = {};
    int m_lastCutCount = 0;
    float m_expectedGain = 0.0f;
    float m_frameMsBeforeCut = 0.0f;
    double m_noCutUntil = -1.0;
    // Loading a map, the first frames and stalls (alt-tab) have low frame rates that say
    // nothing about the GPU: no decisions until this time.
    double m_quietUntil = -1.0;
    double m_graceStart = -1.0;
    const char* m_graceReason = "";
    int m_graceFrames = 0;      // the frames in the grace: logged when they would have been too slow
    double m_graceTime = 0.0;
    bool m_wasGameplay = false;
    // Decision windows in a row with time to spare, and the least spare among them: a knob comes
    // back only when it fits that.
    int m_calm = 0;
    float m_worstSpare = 0.0f;
    mutable char m_summary[320] = {};
};

} // namespace tmvs
