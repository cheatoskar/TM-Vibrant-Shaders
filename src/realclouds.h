#pragma once
#include <cmath>
#include <cstdint>
#include <vector>

#include "noise.h"
#include "settings.h"

namespace tmshaders {
namespace realclouds {

// The realistic clouds of a look in fair weather (PS_CloudsReal in tmvs.hlsl) on the CPU: when they are drawn, their
// layer, and how much of the sun comes through them. The same values as OpenTMF's (tmvs/regs.rs, skyclouds.rs).

inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
inline float smooth(float a, float b, float x) {
    const float t = clamp01((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}

// A look with clouds under the game's or no sky of its own, and no weather. Rain, storm and snow keep PS_Clouds: a
// closed, dark layer. 0 is off, whoever sets it (the look, the player, auto quality).
inline bool fairWeather(const Settings& s) {
    return s.volumetricClouds > 0.0f && s.skyMode < 1 && s.rain <= 0.0f && s.snow <= 0.0f && s.snowCover <= 0.0f && s.lightning <= 0.0f;
}
// RealisticClouds off: the plain layer there too, for slower graphics cards.
inline bool wanted(const Settings& s) { return s.realisticClouds && fairWeather(s); }

// Solid from the middle of the slider on: at the presets' 0.2 to 0.5 a plain blend left a pale veil.
inline float strength(float slider) { return 1.0f - powf(1.0f - clamp01(slider), 6.0f); }

struct Layer {
    float coverage = 0.0f, base = 0.0f, thickness = 0.0f; // m
    float gap = 0.0f;  // how much they thin out around a low sun
    float wind = 0.0f; // time of the wind (s)
};

inline Layer layerOf(const Settings& s, bool sunKnown, float sunHeight, float time) {
    Layer l;
    l.coverage = s.cloudCoverage + 0.05f;
    l.base = s.cloudHeight;
    l.thickness = s.cloudHeight * 0.75f;
    l.thickness = l.thickness < 500.0f ? 500.0f : (l.thickness > 1800.0f ? 1800.0f : l.thickness);
    l.gap = sunKnown ? 0.3f * (1.0f - smooth(0.25f, 0.55f, sunHeight)) : 0.0f;
    l.wind = time * (1.0f + s.wind * 10.0f);
    return l;
}

struct Sample { float r, g, b, a; };

// The noise volume as the shader reads it: repeated, filtered.
inline Sample noiseAt(const std::vector<uint32_t>& texels, int size, float x, float y, float z) {
    const float p[3] = {x * size - 0.5f, y * size - 0.5f, z * size - 0.5f};
    int at[3];
    float f[3];
    for (int i = 0; i < 3; i++) {
        const float whole = floorf(p[i]);
        f[i] = p[i] - whole;
        at[i] = static_cast<int>(whole) % size;
        if (at[i] < 0) at[i] += size;
    }
    float sum[4] = {};
    for (int k = 0; k < 8; k++) {
        const int c[3] = {(at[0] + (k & 1)) % size, (at[1] + (k >> 1 & 1)) % size, (at[2] + (k >> 2)) % size};
        const float w = ((k & 1) ? f[0] : 1.0f - f[0]) * ((k >> 1 & 1) ? f[1] : 1.0f - f[1]) * ((k >> 2) ? f[2] : 1.0f - f[2]);
        const uint32_t t = texels[(static_cast<size_t>(c[2]) * size + c[1]) * size + c[0]];
        for (int i = 0; i < 4; i++) sum[i] += w * static_cast<float>(t >> (i * 8) & 0xFF) / 255.0f; // b, g, r, a
    }
    return {sum[2], sum[1], sum[0], sum[3]};
}

// Share of the sun's light that passes the clouds towards the camera: the shader's march, 40 steps along the sun.
inline float sunThrough(const Layer& l, const float cam[3], const float sun[3]) {
    if (sun[1] < 0.012f || cam[1] > l.base) return 1.0f;
    const int size = 64;
    const std::vector<uint32_t>& texels = noise::cloudVolume(size);
    const float t0 = (l.base - cam[1]) / sun[1];
    const float end = (l.base + l.thickness - cam[1]) / sun[1];
    const float t1 = end < t0 + l.thickness * 6.0f ? end : t0 + l.thickness * 6.0f;
    const int steps = 40;
    const float dt = (t1 - t0) / steps, w = l.wind;
    float od = 0.0f;
    for (int i = 0; i < steps; i++) {
        const float t = t0 + dt * (i + 0.5f);
        const float x = cam[0] + sun[0] * t, y = cam[1] + sun[1] * t, z = cam[2] + sun[2] * t;
        const float hf = (y - l.base) / l.thickness;
        const float ox = x + w * 12.8f, oy = y + w * 1.6f, oz = z + w * 4.8f;
        const Sample sky = noiseAt(texels, size, ox / 19000.0f, 0.37f, oz / 19000.0f);
        const float m = smooth(0.35f, 0.75f, sky.g * 0.6f + sky.r * 0.4f);
        const float h = hf / (0.35f + 0.65f * m);
        if (h >= 1.0f) continue;
        const float cover = l.coverage * (0.8f + 0.42f * m) * (1.0f - l.gap);
        const Sample a = noiseAt(texels, size, ox / 7200.0f, oy / 7200.0f, oz / 7200.0f);
        const Sample b = noiseAt(texels, size, ox / 2700.0f + 0.3f, oy / 2700.0f + 0.1f, oz / 2700.0f + 0.7f);
        const float profile = smooth(0.0f, 0.07f, h) * (1.0f - 0.5f * smooth(0.2f, 1.0f, h));
        const float shape = clamp01(((a.r * 0.55f + a.g * 0.15f + b.r * 0.2f + b.g * 0.1f) * profile - (1.0f - cover)) / 0.42f);
        if (shape <= 0.0f) continue;
        const float dx = w * 20.0f, dy = w * -3.6f, dz = w * 7.6f;
        const Sample n = noiseAt(texels, size, (x + dx) / 1100.0f, (y + dy) / 1100.0f, (z + dz) / 1100.0f);
        const Sample f = noiseAt(texels, size, (x + dx * 1.3f) / 270.0f + n.g * 0.08f, (y + dy * 1.3f) / 270.0f + n.b * 0.08f,
                                 (z + dz * 1.3f) / 270.0f + n.a * 0.08f);
        const float part = (n.g * 0.55f + n.b * 0.3f + n.a * 0.15f) * 0.55f + (f.g * 0.5f + f.b * 0.3f + f.a * 0.2f) * 0.45f;
        const float up = clamp01(hf * 6.0f);
        const float erode = (part * (1.0f - up) + (1.0f - part) * up) * (1.0f - 0.35f * shape);
        od += clamp01((shape - erode) / (1.0f - erode) * 2.2f) * dt;
    }
    const float fade = expf(-t0 / 22000.0f) * smooth(0.012f, 0.07f, sun[1]);
    return 1.0f - (1.0f - expf(-0.035f * od)) * fade;
}

} // namespace realclouds
} // namespace tmshaders
