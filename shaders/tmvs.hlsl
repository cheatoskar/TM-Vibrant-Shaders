// TM Vibrant Shaders - deferred-style post pipeline for TrackMania Forever (Direct3D 9, ps_3_0).
//
// The game renders a finished LDR image plus a depth buffer (made readable through INTZ).
// From depth and the engine's camera matrices this pipeline reconstructs view-space
// position and normals, then re-lights the frame: ambient occlusion, ray-marched sun
// shadows, directional sun light and sky-coloured ambient, aerial perspective,
// volumetric light shafts, physically based bloom, auto exposure, filmic grading and
// post anti-aliasing. Each entry point below is one full-screen pass (see pipeline.cpp).

// ---------------------------------------------------------------------------------
// Frame constants (c0-c19, uploaded once per frame)
// ---------------------------------------------------------------------------------
float4 u_Screen    : register(c0);  // w, h, 1/w, 1/h (full resolution)
float4 u_Proj      : register(c1);  // P00, P11, P20, P21
float4 u_Proj2     : register(c2);  // P22, P32, time (s), frame index
float4 u_ViewToW0  : register(c3);  // view->world rotation row 0, camera world x
float4 u_ViewToW1  : register(c4);  // row 1, camera world y
float4 u_ViewToW2  : register(c5);  // row 2, camera world z
float4 u_SunView   : register(c6);  // sun direction (view space), sun known
float4 u_SunWorld  : register(c7);  // sun direction (world space), daylight factor
float4 u_SunScreen : register(c8);  // sun uv, on-screen fade, in front of camera
float4 u_SunColor  : register(c9);  // rgb, sun light strength
float4 u_SkyColor  : register(c10); // rgb, ambient tint strength
float4 u_Light     : register(c11); // AO strength, AO radius (m), shadow strength, shadow length (m)
float4 u_Atmo      : register(c12); // fog density, height falloff, sun scatter, sky enhance
float4 u_Rays      : register(c13); // god rays, decay, sun glow, highlight boost
float4 u_Bloom     : register(c14); // bloom, radius, lens flare, chromatic aberration
float4 u_Grade0    : register(c15); // exposure mul, auto exposure, contrast, saturation
float4 u_Grade1    : register(c16); // vibrance, temperature, tint, split toning
float4 u_Grade2    : register(c17); // lift, gamma, gain, vignette
float4 u_Post      : register(c18); // film grain, sharpen, fxaa, debug view
float4 u_UpView    : register(c19); // world up in view space, camera height
float4 u_Sky       : register(c20); // sky mode, night amount, sky rotation (rad), sky brightness
float4 u_Sky2      : register(c21); // cloud amount, star amount, effect size, planet size
float4 u_Quality   : register(c22); // AO samples, shadow steps, cloud steps, long shadow steps
float4 u_Weather   : register(c23); // wetness, rain, puddles, water surfaces
float4 u_Cine      : register(c24); // motion blur (shutter), depth of field, focus distance (0 = auto), max blur (px at 1080p)
float4 u_Nature    : register(c25); // grass detail, mowing stripes, wind, dry reflections
float4 u_Clouds    : register(c26); // volumetric clouds, coverage, base height (m), thickness (m)
float4 u_Planet    : register(c27); // planet type, view (0 distant, 1 ring plane), azimuth, elevation (rad)
float4 u_PrevView0 : register(c28); // world -> previous frame's view space: column 0 (rotation, translation)
float4 u_PrevView1 : register(c29); // column 1
float4 u_PrevView2 : register(c30); // column 2
float4 u_PrevProj  : register(c31); // previous frame's P00, P11, P20, P21

// Per-pass constants
float4 u_Pass0 : register(c32);
float4 u_Pass1 : register(c33);

float4 u_Temporal  : register(c34); // TAA on, history valid, noise frame (0..63), long shadows
float4 u_HeightMap : register(c35); // world x/z of the height map corner, world size (m), long shadow range (m)
float4 u_Light2    : register(c36); // neon light spill, game sun direction known (1; -1 = night map, the moon), lightning flash, lightning bolt
float4 u_Water     : register(c38); // water heights (world y): blocks, sea; z: 1 = known, 0 = no water, -1 = guess by colour; w: reach of the screen-space effects (photo mode 3)
float4 u_Snow      : register(c39); // snowfall, snow cover, wind direction (world x, z)
float4 u_BlackHole : register(c40); // black hole direction (world, turns with the sky), size (0 = none)
float4 u_Sky3      : register(c41); // aurora speed, snow flakes on the lens, reflection blur, 1 / haze distance
float4 u_Mat       : register(c44); // x: s13 holds the game's materials (debug view "Materials"); y: s9 holds the focus distance (final pass); z: a night sky replaces the game's (its clouds and their mirror image go); w: tone curve knee
float4 u_Lut       : register(c42); // LUT mix (0 = off), texel scale (N-1)/N, offset 0.5/N; w: lamps keep the game's brightness (night maps, s8 = game image) (final pass)
float4 u_LensEye   : register(c43); // VR: x = uv shift of the lens drops and flakes for this eye (they sit on a plane in front of both eyes, not on each eye's lens); 0 = on the lens
float4 u_Volume    : register(c37); // volumetric light strength, march range (m), global illumination, lens drops
float4 u_Head0     : register(c64); // CarHeadlights (PS_Headlights): strength, cos of the cone's edge, cos of its bright core, range (m)
float4 u_Head1     : register(c65); // the left lamp (world), glare strength
float4 u_Head2     : register(c66); // the right lamp (world), beam strength
float4 u_Head3     : register(c67); // the lamps' aim (world, unit)
float4 u_Neon      : register(c58); // x: 1 = the neon strips are known by their material (s13 g 0 on them, above 0.1 elsewhere; PS_NeonGlow), 0 = by their colour
                                    // y: 1 = the 2006 engine's ground materials (LegacyMaterials): the grass class (g .25, all their ground off the road) gets no wet sheen either; their dirt road (g .30, LegacyWetDirtRoads) keeps it
                                    // z: 1 = the 2006 engine: a neon strip must be a line (neonStripAt), not a blue banner
float4 u_Engine    : register(c46); // EngineLights: x s14 holds the added light; y its extra strength per highlight boost; z the reflections' boost of bright hits (1 as before, 0 off); w the neon strips' glow (BorderGlow)
float4 u_Water2    : register(c51); // x: clean water, 1 = on and the water's height known (the reflection on the game's water mirrors only what it can see, and isn't blurred like the dry track); 0 = as before
float4 u_Wave      : register(c59); // waves (waveSlope): x slope, y 1 / size, w pace (0 = 1); z: 1 = WaterClarity runs (clear water: physical Fresnel, the game's sky mirrored)
                                    // y (EngineLights): the part of the added light taken from the lamp's core, 1 - Floodlights x (1 - LampGlare) (0 = as before, below 0 brighter); z: the part added over the sky (LampSkyHalos: Floodlights x (1 - LampGlare); 0 = dropped, as before); w: Floodlights for the light they spill (1 = as before)
float4 u_LightGrid : register(c52); // LongShadowQuality 1: horizontal light direction (world x, z), the light grid's corner along it and across it (m)
float4 u_LightGrid2 : register(c53); // 1 / light grid size (m), horizontal length of the light direction, margin growth per m of ray, range (m; 0 = s2 is the height map)
float4 u_Clean     : register(c45); // x: clean highlights, 8 = on (night maps: floodlit white isn't tamed as sun glare, the car is no lamp); y: s0 of the lighting pass is the game's float image (GameHdr); zw: the lamp material's glow ramp (GameHdr 2.5, -1; else 0, -1)
float4 u_CasterU   : register(c47); // CasterShadows (occlusion and volumetric passes), the near map in s3: world -> map u
float4 u_CasterV   : register(c48); // world -> map v
float4 u_CasterD   : register(c49); // world -> depth along the light, 0..1 as stored
float4 u_Casters   : register(c50); // x: 1 = the map in s3 is complete; yz: texel size (uv); w: depth bias (map units)
float4 u_FarU      : register(c54); // the same for the whole-track map in s4
float4 u_FarV      : register(c55);
float4 u_FarD      : register(c56);
float4 u_Far       : register(c57);
float4 u_SkyLook   : register(c61); // x: SkyColorElevation, sin of it + 2 (above 1.5: our clear sky's colours as for a sun that high; else the sun's own)
float4 u_RealClouds : register(c62); // x: 1 = realistic clouds (fair weather); y: their wind's time (s); z: how much they thin out around the sun
float4 u_ShadowFilter : register(c60); // x: ShadowFilter, 1 = New (stable long shadows, grass as ground, strength before the blur), 0 = Old (as 1.6)

sampler2D s0 : register(s0);
sampler2D s1 : register(s1);
sampler2D s2 : register(s2);
sampler2D s3 : register(s3);
sampler2D s4 : register(s4);
sampler2D s5 : register(s5);
sampler2D s6 : register(s6);
sampler3D s7 : register(s7); // tiling cloud noise (volume texture)
sampler2D s7e : register(s7); // the sky in every direction above the horizon (lighting pass: skyEnvUV)
sampler2D s8 : register(s8);
sampler2D s9 : register(s9);
sampler2D s10 : register(s10); // volumetric light (lighting pass)
sampler2D s11 : register(s11); // global illumination (lighting pass)
sampler3D s12 : register(s12); // colour look-up table (final pass)
sampler2D s12w : register(s12); // the waves' slope (lighting, clear water: waterfx::buildWaves), wrapped, with mips
sampler2D s13 : register(s13); // the game's materials: r lamp, g car 1 / glass .5 / dirt .3 / grass .25, b water, a light added on top (1; .5 a booster pad, .75 both)
sampler2D s14 : register(s14); // the light the game's additive draws added, float (lighting pass, EngineLights)
sampler2D s15 : register(s15); // GameLight: the light the game's shaders lit each surface with (rgb) and its distance from the eye (w, 0 = none) (lighting pass)

static const float PI = 3.14159265;
static const float SKY_Z = 60000.0;
static const float3 LUMA = float3(0.2126, 0.7152, 0.0722);

// ---------------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------------
float3 toLinear(float3 c) { return c * (c * (c * 0.305306011 + 0.682171111) + 0.012522878); }
float3 toSRGB(float3 c) {
    c = max(c, 0.0);
    float3 s1 = sqrt(c), s2 = sqrt(s1), s3 = sqrt(s2);
    return saturate(0.585122381 * s1 + 0.783140355 * s2 - 0.368262736 * s3);
}
float luma(float3 c) { return dot(c, LUMA); }

float linearDepth(float d) {
    // Hardware depth -> view z. TrackMania uses an infinite far plane (P22 = 1).
    // Sky: the depth of a point a million near distances away. Relative to P22 (the depth of
    // infinity): the VR mod's cockpit projection scales its depth row a little below 1 so far
    // meshes aren't clipped by rounding, and a fixed 0.999999 lost the sky there.
    return (d >= 0.999999 * min(u_Proj2.x, 1.0)) ? SKY_Z : u_Proj2.y / (d - u_Proj2.x);
}

// Screen uv <-> the game's ndc. D3D9 rasterizes pixel i at ndc 2i/W - 1 (pixel centres on
// whole coordinates), but our passes sample it at its texel centre (i + 0.5)/W: half a
// full-res pixel (u_Screen.zw) apart. Ignored, every ray was tilted by it and flat ground
// sank with distance (-0.35 m at 400 m: the water mask lost the pools far away).
float2 uvToNdc(float2 uv) { return float2(uv.x * 2.0 - 1.0 - u_Screen.z, 1.0 - uv.y * 2.0 + u_Screen.w); }
float2 ndcToUV(float2 ndc) { return float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5) + 0.5 * u_Screen.zw; }

float3 viewPosition(float2 uv, float z) {
    float2 ndc = uvToNdc(uv);
    return float3((ndc.x - u_Proj.z) * z / u_Proj.x, (ndc.y - u_Proj.w) * z / u_Proj.y, z);
}

float2 projectToUV(float3 p) {
    return ndcToUV(float2(p.x * u_Proj.x / p.z + u_Proj.z, p.y * u_Proj.y / p.z + u_Proj.w));
}

float3 viewToWorldDir(float3 v) { return v.x * u_ViewToW0.xyz + v.y * u_ViewToW1.xyz + v.z * u_ViewToW2.xyz; }
float3 worldToViewDir(float3 w) { return float3(dot(w, u_ViewToW0.xyz), dot(w, u_ViewToW1.xyz), dot(w, u_ViewToW2.xyz)); }
float3 cameraWorld() { return float3(u_ViewToW0.w, u_ViewToW1.w, u_ViewToW2.w); }
float3 worldPosition(float3 viewPos) { return cameraWorld() + viewToWorldDir(viewPos); }

// Where a (static) world point was on screen in the previous frame. prevZ = its depth then.
float2 reproject(float3 world, out float prevZ) {
    float4 w = float4(world, 1.0);
    float3 v = float3(dot(w, u_PrevView0), dot(w, u_PrevView1), dot(w, u_PrevView2));
    prevZ = v.z;
    return ndcToUV(float2(v.x * u_PrevProj.x / v.z + u_PrevProj.z, v.y * u_PrevProj.y / v.z + u_PrevProj.w));
}

float ign(float2 pixel) {
    // Interleaved gradient noise. With TAA on it changes every frame, so the temporal
    // filter averages it out (more effective samples for AO, shadows, clouds).
    pixel += u_Temporal.z * 5.588238;
    return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}

float hash12(float2 p) {
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

float henyeyGreenstein(float cosTheta, float g) {
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * PI * pow(abs(1.0 + g2 - 2.0 * g * cosTheta), 1.5));
}

// ---------------------------------------------------------------------------------
// Pass 0: linear depth with a 5-tap median (full res, R32F)
//   s0 = hardware depth (INTZ). TrackMania has coplanar layers that z-fight a few cm
//   apart (ground decals); the median removes that pixel noise before normals/AO.
// ---------------------------------------------------------------------------------
float rawZ(float2 uv) { return linearDepth(tex2Dlod(s0, float4(uv, 0, 0)).r); }

float4 PS_LinearDepth(float2 uv : TEXCOORD0) : COLOR0 {
    float2 px = u_Screen.zw;
    float c = rawZ(uv);
    // Snap to the closest layer among neighbours that are within z-fighting distance,
    // so interleaved coplanar layers read as one surface. Real edges are left alone.
    // A neighbour's layer is carried over to this pixel along the surface through it and the
    // pixel behind it (1/z is linear across a plane). Taking the neighbours' own depths, the
    // nearer row of any slanted surface was always within the tolerance: all flat ground was
    // lifted by one row (z / focal px: 0.6 m at 200 m from a high camera, the water no longer
    // matched its height). Each side on its own: a slope across an edge drew outlines. Only a
    // layer clearly in front counts: the depth's own steps, carried over, made speckles.
    // Not where the other side carries this pixel's own surface on: that is a crease (two faces of a
    // block or the arch meeting at an angle), where one face's plane carried past the bend lies in
    // front of the other. Snapped, every pixel one beside the bend came forward a little (0.6% of
    // the distance at most): a dotted line along the seam that the AO turned into dark dots (my
    // capture 318: the START arch, 741 dots in a 600 x 120 crop of the AO, 0 now). A layer that
    // z-fights has the other layer on both sides of a stripe, or no smooth surface beside it.
    float z = c;
    float tolerance = 0.006 * c;
    float carried[4];
    [unroll] for (int i = 0; i < 4; i++) {
        float2 o = (i < 2 ? float2(i * 2 - 1, 0) : float2(0, i * 2 - 5)) * px;
        float inv = 2.0 / rawZ(uv + o) - 1.0 / rawZ(uv + 2.0 * o);
        carried[i] = inv > 0.0 ? 1.0 / inv : SKY_Z;
    }
    [unroll] for (int k = 0; k < 4; k++) {
        float n = carried[k];
        float ahead = c - n;
        float other = carried[k < 2 ? 1 - k : 5 - k]; // the opposite side
        bool smoothOther = abs(other - c) <= 0.0003 * c;
        if (ahead > 0.0003 * c && ahead < tolerance && !smoothOther) z = min(z, n);
    }
    return float4(z, 0, 0, 1);
}

// ---------------------------------------------------------------------------------
// Pass 1: reconstructed view-space normals (full res)
//   s0 = linear depth (R32F)
//   s1 = GameGBuffer (PS_PrepareGBuffer): the game's own normals (world xyz, distance from
//        the eye in w, 0 where no patched shader drew)
//   out = normal.xyz (view space, facing camera), view z (SKY_Z for sky)
// ---------------------------------------------------------------------------------
float sampleZ(float2 uv) { return tex2Dlod(s0, float4(uv, 0, 0)).r; }

float4 prepare(float2 uv, uniform bool gameNormals) {
    float2 px = u_Screen.zw;
    float zc = sampleZ(uv);
    if (zc >= SKY_Z) return float4(0, 0, 0, SKY_Z);

    // Far away the depth comes in steps (24 bits: 2 cm at 250 m) that span two or three pixels of a wall
    // seen head-on, and the normal from the next pixel tilted by them from pixel to pixel. From 80 m on the
    // neighbours are taken 2 (160 m: 3) pixels away: the same surface, a third of the wobble.
    px *= u_ShadowFilter.x > 0.5 ? clamp(floor(zc / 80.0), 1.0, 3.0) : 1.0;
    float zl = sampleZ(uv - float2(px.x, 0)), zr = sampleZ(uv + float2(px.x, 0));
    float zu = sampleZ(uv - float2(0, px.y)), zd = sampleZ(uv + float2(0, px.y));
    float zl2 = sampleZ(uv - float2(2 * px.x, 0)), zr2 = sampleZ(uv + float2(2 * px.x, 0));
    float zu2 = sampleZ(uv - float2(0, 2 * px.y)), zd2 = sampleZ(uv + float2(0, 2 * px.y));

    // Pick the neighbour that best continues the surface (avoids normals bleeding over edges).
    float3 pc = viewPosition(uv, zc);
    bool useLeft = abs(2 * zl - zl2 - zc) < abs(2 * zr - zr2 - zc);
    bool useUp = abs(2 * zu - zu2 - zc) < abs(2 * zd - zd2 - zc);
    float3 dx = useLeft ? pc - viewPosition(uv - float2(px.x, 0), zl) : viewPosition(uv + float2(px.x, 0), zr) - pc;
    float3 dy = useUp ? pc - viewPosition(uv - float2(0, px.y), zu) : viewPosition(uv + float2(0, px.y), zd) - pc;

    float3 n = normalize(cross(dx, dy));
    if (dot(n, pc) > 0) n = -n; // face the camera regardless of the projection's handedness
    if (gameNormals) {
        // The game's normal (normal-mapped on blocks, the car's own shape) only where its shader
        // drew what is seen here: the same distance from the eye as the depth (a road drawn
        // over a block later by a shader without normals isn't), and still a unit vector.
        float4 g = tex2Dlod(s1, float4(uv, 0, 0));
        float len = length(g.xyz);
        float dist = length(pc);
        if (g.w > 0.0 && abs(g.w - dist) < 0.01 * dist + 0.03 && abs(len - 1.0) < 0.05) {
            float3 game = worldToViewDir(g.xyz / len);
            // Two-sided faces (fences, leaves) seen from behind: the side towards the camera.
            n = dot(game, n) < 0.0 ? -game : game;
        }
    }
    return float4(n, zc);
}

float4 PS_Prepare(float2 uv : TEXCOORD0) : COLOR0 { return prepare(uv, false); }
float4 PS_PrepareGBuffer(float2 uv : TEXCOORD0) : COLOR0 { return prepare(uv, true); }

// Half-resolution copy of the normal/depth buffer (closest of each 2x2 block).
//   s0 = full normal/depth, u_Pass0.xy = full-res texel size
float4 PS_DownsampleND(float2 uv : TEXCOORD0) : COLOR0 {
    float2 o = u_Pass0.xy * 0.5;
    float4 a = tex2Dlod(s0, float4(uv + float2(-o.x, -o.y), 0, 0));
    float4 b = tex2Dlod(s0, float4(uv + float2(o.x, -o.y), 0, 0));
    float4 c = tex2Dlod(s0, float4(uv + float2(-o.x, o.y), 0, 0));
    float4 d = tex2Dlod(s0, float4(uv + float2(o.x, o.y), 0, 0));
    float4 r = a;
    if (b.w < r.w) r = b;
    if (c.w < r.w) r = c;
    if (d.w < r.w) r = d;
    return r;
}

// ---------------------------------------------------------------------------------
// Long-range shadows: a world-space height map (top view around the camera) is built
// from the depth of every frame (pipeline.cpp splats the depth buffer into it). The sun
// ray is traced through it, so shadows can be long and casters can be off screen.
// Stored heights are offset by +10000 m; 0 = never seen.
// ---------------------------------------------------------------------------------
// s0 = previous height map, s1 = this frame's splat, s2 = linear depth, u_Pass0.xy = uv shift
// of the map origin since last frame, u_Pass0.z = 1 to drop the history, u_Pass0.w = decay (m,
// 0: the undersides), u_Pass1.x = texel size of the map, yz its new corner (world x, z), w its size
float4 PS_HeightMerge(float2 uv : TEXCOORD0) : COLOR0 {
    float2 puv = uv + u_Pass0.xy;
    float previous = (u_Pass0.z > 0.5 || any(puv < 0.0) || any(puv > 1.0)) ? 0.0 : tex2Dlod(s0, float4(puv, 0, 0)).r;
    float seen = tex2Dlod(s1, float4(uv, 0, 0)).r;
    if (seen <= 0.0) {
        // A one-texel gap between samples of the same surface: fill it with the lower of the
        // two sides (never higher than what was seen, and a wall's edge has only one side).
        float t = u_Pass1.x;
        float l = tex2Dlod(s1, float4(uv - float2(t, 0), 0, 0)).r, r = tex2Dlod(s1, float4(uv + float2(t, 0), 0, 0)).r;
        float u = tex2Dlod(s1, float4(uv - float2(0, t), 0, 0)).r, d = tex2Dlod(s1, float4(uv + float2(0, t), 0, 0)).r;
        float fillX = l > 0.0 && r > 0.0 && abs(l - r) < 0.5 ? min(l, r) : 0.0;
        float fillY = u > 0.0 && d > 0.0 && abs(u - d) < 0.5 ? min(u, d) : 0.0;
        seen = max(fillX, fillY);
    }
    if (seen <= 0.0) return float4(previous, 0, 0, 1);
    // Seen again: the new height wins, but walls only sink slowly. Points that hit a wall
    // top in one frame may miss it in the next; moving cars must not leave a ridge behind.
    // Small differences are the depth's noise, not a missed wall top: the new height wins
    // at once (kept as a running maximum, the noise raised the floor into bumps that shade
    // themselves in blotches under a low moon).
    float drop = previous - seen;
    if (previous <= 0.0 || drop <= 0.5) return float4(seen, 0, 0, 1);
    if (u_Pass0.w <= 0.0) return float4(previous, 0, 0, 1);
    // Seen lower than before: gone (a car drove off, the depth missed the top) only where the
    // camera now sees past the old top. Where it is off screen or hidden, it stays: tilted down
    // (only a sculpture's foot in view) the tops sank by 2.4 m a second, their shadows came and
    // went with the camera angle.
    // The old top and four points half a texel around it (a pole thinner than a texel): the camera
    // must see past all of them.
    float3 top = float3(u_Pass1.y + uv.x * u_Pass1.w, previous - 10000.0, u_Pass1.z + uv.y * u_Pass1.w);
    float h = u_Pass1.x * u_Pass1.w * 0.5;
    bool past = true;
    [unroll] for (int k = 0; k < 5; k++) {
        float2 o = k == 0 ? float2(0, 0) : (k == 1 ? float2(h, 0) : (k == 2 ? float2(-h, 0) : (k == 3 ? float2(0, h) : float2(0, -h))));
        float3 v = worldToViewDir(top + float3(o.x, 0, o.y) - cameraWorld());
        float2 suv = projectToUV(v);
        bool inView = v.z > 0.5 && all(suv > 0.0) && all(suv < 1.0);
        past = past && inView && tex2Dlod(s2, float4(suv, 0, 0)).r > v.z + max(1.0, 0.03 * v.z);
    }
    return float4(past ? max(seen, previous - u_Pass0.w * 3.0) : previous, 0, 0, 1);
}

float4 PS_HeightSplat(float2 data : TEXCOORD0) : COLOR0 {
    return float4(data.x, 0, 0, 1);
}

// s2 = height map. Returns 0 (lit) .. 1 (shadowed). `jitter` (0..1 twice) moves the ray
// sideways by up to a map cell: a low light stretches each 0.6 m cell into a long tooth along
// the shadow's edge; dithered over a cell, the blur after this pass turns them into a soft edge.
float longShadow(float3 pView, float3 nView, float noise, float2 jitter) {
    float3 sun = u_SunWorld.xyz;
    if (sun.y < 0.02) return 0.0;
    float3 origin = worldPosition(pView) + viewToWorldDir(nView) * 0.2;
    origin.xz += (jitter - 0.5) * 0.7;
    float range = u_HeightMap.w;
    float steps = u_Quality.w;
    float occlusion = 0.0;
    [loop] for (int i = 0; i < (int)steps; i++) {
        float t = (i + noise) / steps;
        t = t * t * range + 0.7;
        float3 q = origin + sun * t;
        float2 m = (q.xz - u_HeightMap.xy) / u_HeightMap.z;
        if (any(m < 0.0) || any(m > 1.0)) break;
        float h = tex2Dlod(s2, float4(m, 0, 0)).r;
        if (h > 0.0) {
            // Soft edge that widens with distance (penumbra of the sun disc).
            // A low sun or moon grazes the ground: more margin, or the floor shades itself.
            float above = h - 10000.0 - q.y - (0.35 + t * (0.012 + 0.02 * saturate(1.0 - sun.y * 3.0)));
            occlusion = max(occlusion, saturate(above / (0.3 + t * 0.04)));
            if (occlusion > 0.99) break;
        }
    }
    return occlusion;
}

// CasterShadows: the game's own static meshes drawn from the light (INTZ, depth along the
// light): s3 around the camera (fine), s4 over the whole track (coarse). -1 where the point is
// outside the map, else 0 (lit) .. 1 (shadowed). Four taps, bilinear weights, moved by
// `jitter` within a texel: the blur after this pass and TAA turn the texel steps into a soft edge.
// Without TAA (u_Temporal.x 0, the MSAA default) nothing averages the jitter over frames: the taps moved
// by a fixed per-pixel pattern left a dither the blur can't smooth on thin or distant things (the stands'
// beams, roofs, pillars: their half-res texels have no neighbours at their depth), and it crawled with
// the slightest camera movement (my captures 316, 317: A03, sun 4.8 degrees up). There a fixed 4 x 4
// tent instead: the same value for the same world point in every frame, smooth across texels.
// The receiver goes off its surface by the map's own texel (`nWorld`, `slack` 0..1 where the light
// grazes it): the whole-track map's texels are 0.72 x 0.24 m (2.9 m along the ground under that sun),
// far more than the old fixed 0.1 m + 0.2% of the distance, and its surfaces shaded themselves in
// stripes (acne) that moved with the half-res pixels.
// `foot`: the half-res pixel's size on the surface (m). Far away one pixel covers several of the whole-track
// map's texels: four taps around one point picked a different texel with every tenth of a pixel the camera
// moved (aliasing, worst on distant grass and roofs seen flat). The taps then spread over the pixel (up to
// 4 texels apart), with the bias grown to match.
float casterTaps(sampler2D map, float4 ru, float4 rv, float4 rd, float4 prm, float4 w, float2 jitter, float3 nWorld, float slack, float3 footX, float3 footY) {
    float texelM = max(prm.y / max(length(ru.xyz), 1e-6), prm.z / max(length(rv.xyz), 1e-6));
    // How far one texel stretches over the receiving face: its width over the sine between the face and the
    // map's axis (flat ground under a 5 degree sun: 0.24 m / 0.084 = 2.9 m up the light; a wall the light
    // grazes at 6 degrees: 0.97 m / 0.1 = 10 m). From 4 m on the map can't tell the face's own texels from
    // others in front of it, and its shadow fades out (to 0 at 8 m): lit, as the game draws such faces.
    float3 au = normalize(ru.xyz), av = normalize(rv.xyz);
    float stretch = max(prm.y / max(length(ru.xyz), 1e-6) / max(sqrt(saturate(1.0 - dot(au, nWorld) * dot(au, nWorld))), 0.02),
                        prm.z / max(length(rv.xyz), 1e-6) / max(sqrt(saturate(1.0 - dot(av, nWorld) * dot(av, nWorld))), 0.02));
    const bool filterNew = u_ShadowFilter.x > 0.5;
    float keep = filterNew ? 1.0 - smoothstep(4.0, 8.0, stretch) : 1.0;
    w.xyz += nWorld * (texelM * 1.5 * slack * (filterNew ? 1.0 : 0.0));
    float2 uv = float2(dot(w, ru), dot(w, rv));
    if (any(uv < 0.0) || any(uv > 1.0)) return -1.0;
    if (keep <= 0.0) return 0.0;
    // The bias grows with the map's texel (a texel's width along the light): the whole-track map's
    // texels are 1.4 m, and with the fixed bias distant grass and dirt shaded themselves in dark,
    // horizontally streaked stipple (shadow acne; my screens 215, 235, 236: seen from high above).
    float d = dot(w, rd) - prm.w - prm.y / max(length(ru.xyz), 1e-6) * length(rd.xyz);
    // Past the map's depth window (along the light, beyond its far end) the cleared depth (1.0) lies in
    // front of the receiver: everything there tested as shadowed, a dark area with the map's square
    // texel edges that moved with the near map (it follows the camera). Not in this map.
    if (d > 1.0) return -1.0;
    float2 t = prm.yz;
    [branch] if (u_Temporal.x < 0.5 && filterNew) {
        float2 cellT = uv / t - 0.5;
        // The half-res pixel's footprint in the map, per axis (texels; at least 1, at most 4): the
        // surface's step for one pixel across and one down, each taken into the map. One size for both
        // axes, from the footprint's long side seen at a flat angle, smeared the shadows on flat ground
        // and water far away along the light, up to 2 m (my screens 394/395: "like 144p" on the water).
        float2 ax = abs(float2(dot(footX, ru.xyz), dot(footX, rv.xyz)) / t);
        float2 ay = abs(float2(dot(footY, ru.xyz), dot(footY, rv.xyz)) / t);
        float2 spread2 = clamp(max(ax, ay), 1.0, 4.0);
        float spread = max(spread2.x, spread2.y);
        [branch] if (spread > 1.01) {
            float dd = d - (spread - 1.0) * prm.w;
            float sumS = 0.0;
            [unroll] for (int j = 0; j < 4; j++) {
                [unroll] for (int i = 0; i < 4; i++) {
                    float2 o = float2(i, j) - 1.5;
                    float2 q = floor(cellT + o * spread2) + 0.5;
                    float2 a = 2.0 - abs(o);
                    sumS += (tex2Dlod(map, float4(q * t, 0, 0)).r < dd ? 1.0 : 0.0) * a.x * a.y;
                }
            }
            return sumS / 16.0 * keep;
        }
        // 4 x 4 texels around the point, tent weights (1.5 texels wide): continuous as it moves.
        float2 baseT = floor(cellT) - 1.0;
        float sum = 0.0, wsum = 0.0;
        [unroll] for (int j = 0; j < 4; j++) {
            [unroll] for (int i = 0; i < 4; i++) {
                float2 k = baseT + float2(i, j);
                float2 a = saturate(1.5 - abs(k - cellT));
                float wt = a.x * a.y;
                sum += (tex2Dlod(map, float4((k + 0.5) * t, 0, 0)).r < d ? 1.0 : 0.0) * wt;
                wsum += wt;
            }
        }
        return sum / max(wsum, 1e-4) * keep;
    }
    float2 cell = uv / t - 0.5 + (jitter - 0.5);
    float2 f = frac(cell);
    float2 c = (floor(cell) + 0.5) * t;
    float s00 = tex2Dlod(map, float4(c, 0, 0)).r < d ? 1.0 : 0.0;
    float s10 = tex2Dlod(map, float4(c + float2(t.x, 0), 0, 0)).r < d ? 1.0 : 0.0;
    float s01 = tex2Dlod(map, float4(c + float2(0, t.y), 0, 0)).r < d ? 1.0 : 0.0;
    float s11 = tex2Dlod(map, float4(c + t, 0, 0)).r < d ? 1.0 : 0.0;
    return lerp(lerp(s00, s10, f.x), lerp(s01, s11, f.x), f.y) * keep;
}

float casterShadow(float3 pView, float3 nView, float2 jitter, float car, float grass, float3 footX, float3 footY) {
    // Off the surface a little along its normal: grazing light must not find the surface itself.
    // And as far towards the light: the normal is rebuilt from the depth and tilts from pixel to
    // pixel on curved panels, and a low sun (A01 at sunset, 5 degrees) lit and shaded the Stadium
    // car's fenders column by column (my screen 185); the step towards the light holds for any
    // normal. Twice the normal's step where the light grazes the surface.
    // The detail grass (grass 1: the blades around the camera, a hand high) takes the ground's normal:
    // the normals rebuilt from the blades point anywhere and moved the test from pixel to pixel.
    float3 nWorld = lerp(viewToWorldDir(nView), float3(0, 1, 0), grass);
    float r = 0.1 + 0.002 * pView.z;
    float ndl = saturate(dot(nWorld, u_SunWorld.xyz));
    float4 w = float4(worldPosition(pView) + nWorld * r * (2.0 - ndl) + u_SunWorld.xyz * (r * 2.0 + car * 1.5), 1.0);
    float slack = sqrt(saturate(1.0 - ndl * ndl));
    float s = u_Casters.x > 0.5 ? casterTaps(s3, u_CasterU, u_CasterV, u_CasterD, u_Casters, w, jitter, nWorld, slack, footX, footY) : -1.0;
    // The last 5% towards the near map's edge fade into the whole-track map: its bias and texels are
    // coarser, and a hard switch drew the near map's square around the camera.
    if (u_Far.x > 0.5 && u_ShadowFilter.x < 0.5) {
        if (s < 0.0) s = casterTaps(s4, u_FarU, u_FarV, u_FarD, u_Far, w, jitter, nWorld, slack, footX, footY);
    } else if (u_Far.x > 0.5) {
        float fade = 0.0;
        if (s >= 0.0) {
            float2 nuv = float2(dot(w, u_CasterU), dot(w, u_CasterV));
            float2 e = min(nuv, 1.0 - nuv);
            fade = saturate(min(e.x, e.y) * 20.0);
        }
        [branch] if (fade < 1.0) {
            float f = casterTaps(s4, u_FarU, u_FarV, u_FarD, u_Far, w, jitter, nWorld, slack, footX, footY);
            if (f >= 0.0) s = s >= 0.0 ? lerp(f, s, fade) : f;
        }
    }
    return s;
}

// The same for a point in the haze (volumetric light): one tap, 1 = lit, -1 = outside both maps.
float casterLit(float3 world) {
    float4 w = float4(world, 1.0);
    float2 uv = float2(dot(w, u_CasterU), dot(w, u_CasterV));
    if (u_Casters.x > 0.5 && all(uv > 0.0) && all(uv < 1.0)) return tex2Dlod(s3, float4(uv, 0, 0)).r < dot(w, u_CasterD) - u_Casters.w ? 0.0 : 1.0;
    uv = float2(dot(w, u_FarU), dot(w, u_FarV));
    if (u_Far.x > 0.5 && all(uv > 0.0) && all(uv < 1.0)) return tex2Dlod(s4, float4(uv, 0, 0)).r < dot(w, u_FarD) - u_Far.w ? 0.0 : 1.0;
    return -1.0;
}

// LongShadowQuality 1: the same test without stepping. The 24 steps above lie metres apart far
// along the ray (9 m at the end of 120 m): a wall top one or two map cells thick is hit by some
// rays and missed by their neighbours, so a low light drew its shadow weak and grainy, cut off
// where the steps stopped hitting it, and changing with the distance to the wall as the car moved.
// Here a grid turned to the light holds for every cell the highest the ray from it must clear
// (PS_LightGridInit / PS_LightGridSweep): every cell along the ray counts, one lookup.
// s2 = light grid (r: height + 10000 - drop of the ray to it, 0 = nothing; g: distance to it, m)
float longShadowGrid(float3 pView, float3 nView) {
    float3 sun = u_SunWorld.xyz;
    if (sun.y < 0.02) return 0.0;
    // Off a wall face by more than a grid cell: the grid holds the wall's top one cell wider than
    // the wall (and the lookups blend the next cell in), its face lit by a low light came out in
    // dark stripes, one per grid row.
    float3 nWorld = viewToWorldDir(nView);
    // Floors take no step sideways (it is for wall faces): far away the normal rebuilt from the
    // depth wavers from pixel to pixel, the step with it, and each pixel of a road or a lawn read
    // another grid cell: dark speckles all over distant ground (my screens 225, 226, 235).
    float floor01 = smoothstep(0.6, 0.95, abs(nWorld.y));
    float3 origin = worldPosition(pView) + nWorld * 0.2 + float3(nWorld.x, 0.0, nWorld.z) * (1.6 * (1.0 - floor01)) / u_LightGrid2.x / 1024.0;
    const float t0 = 0.7; // as the trace's first step: the receiver's own wall stays out
    float3 q = origin + sun * t0;
    float2 along = float2(dot(q.xz, u_LightGrid.xy), dot(q.xz, float2(-u_LightGrid.y, u_LightGrid.x)));
    float2 uv = (along - u_LightGrid.zw) * u_LightGrid2.x;
    if (any(uv < 0.0) || any(uv > 1.0)) return 0.0;
    float2 caster = tex2Dlod(s2, float4(uv, 0, 0)).rg;
    // Penumbra across the light: four lookups side by side, as far apart as the edge is soft
    // in height (wider the farther the caster). One row of cells alone ends its shadow where its
    // own highest cell does: a low light drew each row's end as a tooth metres long.
    float t = t0 + max(caster.g, 0.0) / u_LightGrid2.y;
    float width = (0.3 + t * 0.04) * u_LightGrid2.x;
    // What a caster must rise above; the margin grows with the distance (the depth's precision and
    // the grid's cells: a lawn's own bumps shaded it in dots far away).
    float level = q.y + 0.35 + pView.z * 0.004 + t0 * u_LightGrid2.z + 10000.0;
    // A wall face (not a floor): casters within three cells of it are its own top (or the next
    // block's), not a shadow. Its normal, rebuilt from the depth, wavers from pixel to pixel far away
    // and the step off the face with it: a low light grazing the face drew it in a dithered pattern
    // of dark grid cells (my screen 215, the barrier wall 330 m off at sunset), changing with the
    // camera. Those fade out between three and six cells; the screen-space trace shades what is near.
    // Floors keep them near the camera (a wall's foot in its shadow), with a soft change between (a wall's
    // rounded top); far away a floor's own window grows too (3 cells every 60 m): a lawn 160 m off at
    // sunset was half shaded by its own bumps in blotches (my screen 225, the grid from the depth).
    float cell3 = 3.0 / u_LightGrid2.x / 1024.0;
    // Farther away the face's own top reaches farther (its normal wavers more): 3 cells near, 3 more
    // every 120 m (the stadium's facade 150 m off in vertical dotted streaks, my screen 225).
    float own = cell3 * (1.0 + pView.z / 120.0);
    float occlusion = 0.0;
    [unroll] for (int k = 0; k < 4; k++) {
        float2 c = tex2Dlod(s2, float4(uv.x, uv.y + (k - 1.5) * 0.5 * width, 0, 0)).rg;
        // r < 5000: nothing seen towards the light (or a blend with nothing). The last fifth of the
        // range fades: every cell counts now, a tall caster's shadow would end in a straight cut.
        float tc = t0 + c.g / u_LightGrid2.y;
        // On a floor what lies within two cells must rise 0.6 m more: the lawn's and the dirt's own
        // bumps (the grid holds each cell's highest of four) shaded the ground beside them in dark
        // dots (my screens 225, 235: grass from a high camera).
        // And farther along the ray 3 cm per metre more (about 2 degrees of sun): a low sun grazes the
        // ground, and its gentle rise (heights from the depth) shaded it in a dither.
        float lv = level + floor01 * (0.6 * saturate(1.0 - (tc - t0) / (cell3 * 0.667)) + tc * 0.03);
        if (c.r > 5000.0) occlusion += saturate((c.r - lv) / (0.3 + tc * 0.04)) * saturate((u_LightGrid2.w - tc) * 5.0 / u_LightGrid2.w) * lerp(saturate((tc - t0) / own - 1.0), saturate((tc - t0) / (cell3 * pView.z / 60.0 + 1e-3) - 1.0), floor01);
    }
    return occlusion * 0.25;
}

// The light grid: 1024^2 cells of the height map's size, turned so that +x points to the light
// (horizontally). Corner and direction in u_LightGrid, s0 = height map (point sampled).
// out.r = highest height of the four map cells around the cell (+10000, 0 = never seen): a wall
// top thinner than a cell must not fall between two cells of the turned grid.
float4 PS_LightGridInit(float2 uv : TEXCOORD0) : COLOR0 {
    float2 a = u_LightGrid.zw + uv / u_LightGrid2.x;
    float2 xz = a.x * u_LightGrid.xy + a.y * float2(-u_LightGrid.y, u_LightGrid.x);
    float2 m = (xz - u_HeightMap.xy) / u_HeightMap.z;
    if (any(m < 0.0) || any(m > 1.0)) return 0;
    float t = u_Pass0.x; // half a map cell
    float h = max(max(tex2Dlod(s0, float4(m + float2(-t, -t), 0, 0)).r, tex2Dlod(s0, float4(m + float2(t, -t), 0, 0)).r),
                  max(tex2Dlod(s0, float4(m + float2(-t, t), 0, 0)).r, tex2Dlod(s0, float4(m + float2(t, t), 0, 0)).r));
    return float4(h, 0, 0, 1);
}

// One sweep towards the light: each cell takes the best of itself and three cells further on,
// lowered by how far the ray climbs (and its margin grows) on the way there. Four sweeps of
// four cover 256 cells. s0 = previous sweep (point sampled), u_Pass0.xyz = the three offsets
// (uv), w = drop per uv unit; u_Pass1.x = metres per uv unit.
float4 PS_LightGridSweep(float2 uv : TEXCOORD0) : COLOR0 {
    float2 best = tex2Dlod(s0, float4(uv, 0, 0)).rg;
    [unroll] for (int j = 0; j < 3; j++) {
        float o = j == 0 ? u_Pass0.x : (j == 1 ? u_Pass0.y : u_Pass0.z);
        float2 v = tex2Dlod(s0, float4(uv.x + o, uv.y, 0, 0)).rg;
        float s = v.r - o * u_Pass0.w;
        if (uv.x + o < 1.0 && v.r > 0.0 && s > best.r) best = float2(s, v.g + o * u_Pass1.x);
    }
    return float4(best, 0, 1);
}

// ---------------------------------------------------------------------------------
// Volumetric light: sun shafts with real shadows in the haze, also with the sun off screen.
// 1. Shadow height map (256^2 over the height map's area): for every column, the height
//    below which the sun is blocked. One walk towards the sun per column, so the march
//    along the view ray below needs a single lookup per step.
//    s0 = height map. out.r = shadow height + 10000 (0 = nothing known: lit)
// ---------------------------------------------------------------------------------
float4 PS_ShadowHeight(float2 uv : TEXCOORD0) : COLOR0 {
    float3 sun = u_SunWorld.xyz;
    float hl = length(sun.xz);
    if (sun.y < 0.02 || hl < 1e-3) return 0;
    float2 dir = sun.xz / hl / u_HeightMap.z; // uv per metre towards the sun
    float slope = sun.y / hl;                 // the sun ray climbs this much per metre
    float best = 0.0;
    [loop] for (int i = 0; i < 40; i++) {
        float d = pow((i + 0.5) / 40.0, 1.5) * 160.0;
        float2 m = uv + dir * d;
        if (any(m < 0.0) || any(m > 1.0)) break;
        float h = tex2Dlod(s0, float4(m, 0, 0)).r;
        if (h > 0.0) best = max(best, h - d * slope);
    }
    return float4(best, 0, 0, 1);
}

// 2. March the view ray through the haze (half res). s0 = half normal/depth,
//    s1 = shadow height map, s3/s4 = CasterShadows maps (where complete), u_Pass0.x = steps.
//    out.r = lit fraction of the haze along the ray, out.g = lit path length / range
float4 PS_Volumetric(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float z = tex2Dlod(s0, float4(uv, 0, 0)).w;
    float3 rdView = normalize(viewPosition(uv, 1.0));
    float dist = z >= SKY_Z ? 1e6 : z / max(rdView.z, 1e-3);
    float range = min(dist, u_Volume.y);
    float3 rd = viewToWorldDir(rdView);
    float3 cam = cameraWorld();
    float steps = u_Pass0.x;
    float noise = ign(vpos);
    float falloff = max(u_Atmo.y * 0.012, 1e-4);
    float lit = 0.0, total = 0.0, prev = 0.0;
    [loop] for (int i = 0; i < (int)steps; i++) {
        // More samples close to the camera, where shafts are sharp and large.
        float f = (i + noise) / steps;
        float t = f * f * range;
        float dt = t - prev;
        prev = t;
        float3 p = cam + rd * t;
        // CasterShadows: the same maps as the shadows on the ground (the shafts' gaps line up
        // with them); the height map's shadow heights beyond them.
        float l = u_Casters.x > 0.5 || u_Far.x > 0.5 ? casterLit(p) : -1.0;
        if (l < 0.0) {
            float2 m = (p.xz - u_HeightMap.xy) / u_HeightMap.z;
            float sh = (any(m < 0.0) || any(m > 1.0)) ? 0.0 : tex2Dlod(s1, float4(m, 0, 0)).r;
            l = sh > 0.0 ? saturate((p.y - (sh - 10000.0)) * 0.7 + 0.5) : 1.0;
        }
        float w = dt * exp(-max(p.y - cam.y, 0.0) * falloff); // thinner haze higher up
        lit += l * w;
        total += w;
    }
    // The rest of the ray up to `range` (after the last sample) counts as lit.
    float rest = max(range - prev, 0.0);
    lit += rest;
    total += rest;
    return float4(total > 0.0 ? lit / total : 1.0, lit / u_Volume.y, 0, 1);
}

// In-scattered sun light from the volumetric pass: dark gaps where shadows cross the haze,
// bright shafts in between. Returns (extra light, lit fraction for the regular haze).
float4 volumetricLight(float2 uv, float3 rd, float daylight) {
    if (u_Volume.x <= 0.0) return float4(0, 0, 0, 1);
    // Through a 4 x 4 box of the half-res march (four bilinear taps): its steps are offset per pixel
    // (noise) and nothing averaged that without TAA: a fine checker over dark walls and underpasses
    // (my screen 252, ten times the game's speckles).
    float2 o = u_Screen.zw * 2.0;
    float2 v = (tex2Dlod(s10, float4(uv + float2(-o.x, -o.y), 0, 0)).rg + tex2Dlod(s10, float4(uv + float2(o.x, -o.y), 0, 0)).rg +
                tex2Dlod(s10, float4(uv + float2(-o.x, o.y), 0, 0)).rg + tex2Dlod(s10, float4(uv + o, 0, 0)).rg) * 0.25;
    float mu = dot(rd, u_SunWorld.xyz);
    float phase = henyeyGreenstein(mu, 0.6) * 0.6 + 0.05;
    float haze = 1.0 - exp(-v.y * u_Volume.y * (u_Atmo.x * 0.0009 + 0.0015) * 3.0);
    float3 shaft = u_SunColor.rgb * daylight * phase * haze * u_Volume.x;
    return float4(shaft, lerp(1.0, v.x, saturate(u_Volume.x)));
}

// ---------------------------------------------------------------------------------
// Pass 2: ambient occlusion + ray-marched sun shadows (half res)
//   s0 = half normal/depth, s1 = full normal/depth, s2 = height map (long shadows),
//   s3/s4 = CasterShadows maps (near, whole track; where complete)
//   out.r = AO visibility, out.g = sun visibility, out.b = long-shadow visibility
// ---------------------------------------------------------------------------------
float4 PS_OcclusionShadow(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float4 nd = tex2Dlod(s0, float4(uv, 0, 0));
    if (nd.w >= SKY_Z) return float4(1, 1, 1, 1);
    // The car (s5 = the game's materials, g 1; u_Mat.x: known) does not shade itself. Its normals are
    // rebuilt from the depth and tilt from pixel to pixel on the curved panels; the screen-space trace
    // (half res) and the caster maps (8 cm a texel near the camera, the car drawn into them too) shaded
    // its pods, wing and fenders in blocks and stairs 2-4 px wide, at sunset and by day (my screens
    // 185, 200, 201). The game's image already has the car's own shading. A bridge or the stands
    // still shade it: the caster test starts 1.5 m towards the light, above the car.
    float matG = u_Mat.x > 0.5 ? tex2Dlod(s5, float4(uv, 0, 0)).g : 0.0;
    float car = saturate(matG * 2.0 - 1.0);
    // Grass (the class's g 64/255; not dirt's 77): Stadium's detail grass is blades a hand high around
    // the camera (VDep Fence, StadiumGrassFence), the grass beyond is flat. The blades occluded each other
    // in the AO and the sun trace: a dark octagon around the camera that moved with it, 30% darker than
    // the grass outside it, where the game shows no edge (my captures 324/325, 311). Grass doesn't occlude
    // grass here; everything else (kerbs, walls, the car) still darkens it.
    float grass = u_Mat.x > 0.5 && u_ShadowFilter.x > 0.5 && abs(matG - 0.251) < 0.03 ? 1.0 : 0.0;
    float3 p = viewPosition(uv, nd.w);
    float3 n = nd.xyz;
    // The detail grass: the ground's normal (its blades' rebuilt normals point anywhere).
    float3 nS = grass > 0.5 ? worldToViewDir(float3(0, 1, 0)) : n;
    float noise = ign(vpos);
    // Changes every frame too (a fixed per-pixel pattern can't be averaged by TAA: the blur
    // turned it into blotches that slid over the floor with the camera).
    // Without TAA nothing averages it over frames: interleaved gradient noise then too (white
    // noise stayed as grain in the long shadows after the blur).
    float noise2 = u_Temporal.x > 0.5 ? frac(hash12(vpos + 17.31) + u_Temporal.z * 0.618034) : ign(vpos + float2(47.0, 17.0));

    // --- Ambient occlusion (horizon-based, normal-aware) ---
    float radius = u_Light.y;
    float projScale = abs(u_Proj.y) * 0.5 * u_Screen.y * 0.5; // half-res pixels per metre at z = 1
    float radiusPx = clamp(radius * projScale / p.z, 3.0, u_Screen.y * 0.1);
    float occlusion = 0.0;
    const float AO_SAMPLES = u_Quality.x;
    float angle = noise * 2.0 * PI;
    [loop] for (int i = 0; i < (int)AO_SAMPLES; i++) {
        float t = (i + noise2) / AO_SAMPLES;
        float a = angle + t * 9.0 * 2.0 * PI; // spiral
        float2 suv = uv + float2(cos(a), sin(a)) * (radiusPx * t + 1.0) * u_Screen.zw * 2.0;
        float3 v = viewPosition(suv, tex2Dlod(s0, float4(suv, 0, 0)).w) - p;
        float vv = dot(v, v);
        float cosine = dot(v, nS) * rsqrt(vv + 1e-6);
        float minDist = 0.01 * p.z; // below depth precision / z-fighting
        float occ = saturate(cosine - 0.12) * saturate(1.0 - vv / (radius * radius)) * saturate(vv / (minDist * minDist) - 1.0);
        [branch] if (grass > 0.5 && occ > 0.0) occ *= abs(tex2Dlod(s5, float4(suv, 0, 0)).g - 0.251) < 0.03 ? 0.0 : 1.0;
        occlusion += occ;
    }
    float ao = saturate(1.0 - occlusion * 2.2 / AO_SAMPLES);
    ao = ao * ao;
    ao = lerp(1.0, ao, saturate(1.5 - p.z / (250.0 * u_Water.w))); // fade far away
    // Nor does the car occlude itself: with MSAA its shell is missing from the readable depth in places (captures
    // 295, 302, 307: the copy of the body has the inner structure 0.3 m behind it), and the AO then drew the
    // suspension and the road's grates through the side pods and the wing. The game's image has the car's own
    // shading; what the car casts on the road stays (those pixels aren't car).
    ao = lerp(ao, 1.0, car);

    // --- Screen-space sun shadows (traced against the full-resolution depth) ---
    float sunVis = 1.0;
    float3 l = u_SunView.xyz;
    float ndl = dot(nS, l);
    if (u_SunView.w > 0.5 && ndl > 0.0 && u_Light.z > 0.0) {
        const float STEPS = u_Quality.y;
        float maxLen = u_Light.w;
        float3 origin = p + nS * (0.02 + p.z * 0.003);
        float hit = 0.0;
        [loop] for (int s = 0; s < (int)STEPS; s++) {
            float t = (s + noise) / STEPS;
            t = t * t * maxLen + 0.08;
            float3 q = origin + l * t;
            if (q.z <= 0.21) break;
            float2 quv = projectToUV(q);
            if (any(quv < 0.0) || any(quv > 1.0)) break;
            float sceneZ = tex2Dlod(s1, float4(quv, 0, 0)).w;
            float delta = q.z - sceneZ;
            if (delta > 0.02 + q.z * 0.004 && delta < 0.3 + t * 0.12 &&
                (grass < 0.5 || abs(tex2Dlod(s5, float4(quv, 0, 0)).g - 0.251) >= 0.03)) {
                float edge = min(min(quv.x, 1.0 - quv.x), min(quv.y, 1.0 - quv.y));
                hit = saturate(edge * 20.0);
                break;
            }
        }
        // Grazing sun: rely less on the trace (depth precision) and more on N.L.
        hit *= saturate(ndl * 6.0) * (1.0 - car);
        sunVis = 1.0 - hit * saturate(1.5 - p.z / (300.0 * u_Water.w));
    }
    float longVis = 1.0;
    // Also slightly away from the light: the lighting pass uses smoothed normals, so a noisy
    // raw normal that faces away here would leave a lit dot in the middle of a shadow.
    if (u_Temporal.w > 0.0 && u_SunView.w > 0.5 && ndl > -0.25) {
        // Interleaved gradient noise: even, so the blur below removes it (no blotches).
        float2 jitter = float2(noise2, frac(noise2 * 13.71 + noise));
        // CasterShadows: the map of the game's meshes where it reaches; beyond it the light grid
        // (LongShadowQuality 1) or the trace.
        // The half-res pixel's footprint on the surface (world, m): where the rays through the next pixel
        // across and the next one down meet the surface's plane, from here. Seen at a flat angle the step
        // down is long (up to 4 x, as the cosine's limit before), the step across stays a pixel wide.
        float3 v0 = viewPosition(uv, 1.0);
        float3 vx = viewPosition(uv + float2(u_Screen.z * 2.0, 0.0), 1.0) - v0;
        float3 vy = viewPosition(uv + float2(0.0, u_Screen.w * 2.0), 1.0) - v0;
        // (d/dv of v p.z (n.v0) / (n.v) at v0; n.v kept at a quarter of |v0| or more.)
        float nv = dot(nS, v0);
        nv = (nv < 0.0 ? -1.0 : 1.0) * max(abs(nv), 0.25 * length(v0));
        float3 footX = viewToWorldDir((vx * nv - v0 * dot(nS, vx)) * (p.z / nv));
        float3 footY = viewToWorldDir((vy * nv - v0 * dot(nS, vy)) * (p.z / nv));
        float casters = u_Casters.x > 0.5 || u_Far.x > 0.5 ? casterShadow(p, n, jitter, car, grass, footX, footY) : -1.0;
        float occluded = casters >= 0.0 ? casters
                         : (u_LightGrid2.w > 0.5 ? longShadowGrid(p, nS) : longShadow(p, nS, frac(noise + 0.5), jitter));
        longVis = 1.0 - occluded * u_Temporal.w;
        sunVis = min(sunVis, longVis);
    }
    // ShadowFilter New: how much of the sun's shadow a surface takes (by N.L, floors by the sun's height)
    // is weighed in here, before the blur, not per full-res pixel in the lighting. There it came from the
    // pixel's own normal, and far away (and on the detail grass) those normals waver from pixel to pixel:
    // ground and walls lying evenly in the stands' long shadow came out as salt-and-pepper noise
    // (captures 356, 358 with the game's own maps: in the previewer 416 speckles per mille on the grass,
    // 15 with LongShadows 0). The blur below averages what is left.
    [branch] if (u_ShadowFilter.x > 0.5 && u_SunView.w > 0.5) {
        float3 nW = viewToWorldDir(nS);
        float floorUp = smoothstep(0.75, 0.92, nW.y);
        float strength = lerp(smoothstep(0.02, 0.3, dot(nS, u_SunView.xyz)), saturate(u_SunWorld.y * 4.0), floorUp);
        sunVis = 1.0 - (1.0 - sunVis) * strength;
        longVis = 1.0 - (1.0 - longVis) * strength;
    }
    return float4(ao, sunVis, longVis, 1);
}

// Depth-aware separable blur of AO/shadow (half res).
//   s0 = AO/shadow, s1 = half normal/depth, u_Pass0.xy = direction * texel
float4 PS_BilateralBlur(float2 uv : TEXCOORD0) : COLOR0 {
    float4 centerND = tex2Dlod(s1, float4(uv, 0, 0));
    float3 sum = 0;
    float wsum = 0;
    [unroll] for (int i = -4; i <= 4; i++) {
        float2 suv = uv + u_Pass0.xy * i;
        float4 nd = tex2Dlod(s1, float4(suv, 0, 0));
        float w = exp(-i * i / 10.0);
        w *= exp(-abs(nd.w - centerND.w) / (0.02 * centerND.w + 0.05));
        // The normals' weight eases off with distance (to none at 120 m): far away the normals rebuilt
        // from the depth waver from pixel to pixel, every neighbour counted as another surface and the
        // shadows' dither stayed as speckles on distant grass and walls (my screens 225, 226, 235).
        // Never pow(0, 0): Direct3D 9 makes it 1, but D3D9On12 (the VR mod) computes exp2(0 * log2(0)) by
        // IEEE rules, a NaN, and every surface past 120 m next to one facing away came out black.
        w *= pow(max(saturate(dot(nd.xyz, centerND.xyz)), 1e-4), 4.0 * saturate(1.0 - centerND.w / 120.0)) + 0.001;
        sum += tex2Dlod(s0, float4(suv, 0, 0)).rgb * w;
        wsum += w;
    }
    return float4(sum / max(wsum, 1e-4), 1);
}

// ---------------------------------------------------------------------------------
// Screen-space global illumination (quarter res): one diffuse bounce. Every visible surface
// that faces this pixel lights it with its own colour from the game's image: green from
// the grass on the walls, red from the car on the road, blue from the neon borders.
//   s0 = half normal/depth, s1 = scene colour (sRGB, bilinear), u_Pass0.x = samples,
//   u_Pass0.y = radius (m), u_Pass0.z = frame, u_Pass0.w = TAA off. out.rgb = bounced light (linear)
// ---------------------------------------------------------------------------------
float4 PS_GI(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float4 nd = tex2Dlod(s0, float4(uv, 0, 0));
    if (nd.w >= SKY_Z) return 0;
    float3 p = viewPosition(uv, nd.w);
    float3 n = nd.xyz;
    // u_Pass0.z: frame (0..63), the noise changes every frame; PS_GITemporal averages it.
    float2 seed = vpos + u_Pass0.z * 5.588238;
    float noise = frac(52.9829189 * frac(dot(seed, float2(0.06711056, 0.00583715))));
    // Without TAA (u_Pass0.w) the step along the spiral is interleaved gradient noise as well: the
    // white noise of the hash came out of the blur as blotches that changed every frame.
    float2 seed2 = vpos.yx + float2(23.0, 61.0) + u_Pass0.z * 3.141593;
    float noise2 = u_Pass0.w > 0.5 ? frac(52.9829189 * frac(dot(seed2, float2(0.06711056, 0.00583715))))
                                   : frac(hash12(vpos + 41.7) + u_Pass0.z * 0.618034);
    float radius = u_Pass0.y;
    float projScale = abs(u_Proj.y) * 0.5 * u_Screen.y * 0.25; // quarter-res pixels per metre at z = 1
    float radiusPx = clamp(radius * projScale / p.z, 2.0, u_Screen.y * 0.08);
    float samples = u_Pass0.x;
    float3 sum = 0;
    float angle = noise * 2.0 * PI;
    [loop] for (int i = 0; i < (int)samples; i++) {
        float t = (i + noise2) / samples;
        float a = angle + t * 7.0 * 2.0 * PI;
        float2 suv = uv + float2(cos(a), sin(a)) * (radiusPx * sqrt(t) + 1.0) * u_Screen.zw * 4.0;
        if (any(suv < 0.0) || any(suv > 1.0)) continue;
        float4 snd = tex2Dlod(s0, float4(suv, 0, 0));
        if (snd.w >= SKY_Z) continue;
        float3 d = viewPosition(suv, snd.w) - p;
        float dd = dot(d, d) + 1e-4;
        float3 dir = d * rsqrt(dd);
        // Lambert at the receiver and at the sender (it has to face us), soft distance falloff.
        // Form factor: each sample stands for 1/N of the disc (pi r^2), seen under
        // cos * cos / (pi d^2). Close facing surfaces (a wall next to the road) bounce most.
        float w = saturate(dot(n, dir)) * saturate(dot(snd.xyz, -dir)) * radius * radius / max(dd, 0.1 * radius * radius);
        sum += toLinear(tex2Dlod(s1, float4(suv, 0, 0)).rgb) * w;
    }
    // Fades out far away, where the radius is below a pixel.
    float fade = saturate(2.0 - p.z / (120.0 * u_Water.w));
    return float4(min(sum / samples * fade, 4.0), 1);
}

// Without TAA (u_Pass0.y) nothing averages the bounce light after this pass. The cross clamp of the
// TAA path is far narrower than the blurred GI's blotches (its neighbours sit inside one), so it held
// the history to this frame and the light boiled on the road around the car and on the car. Here the
// history is clipped to the mean +- 2 standard deviations of the 3 x 3 texels two quarter-res texels
// apart (past a blotch) and keeps a longer share (this frame at least 0.06). The car has no motion
// vectors and moves with a chasing camera: where the camera's reprojection lands on another depth
// (the car, the road coming out from under it) the same screen spot's history is taken if its
// depth fits.
float4 giTemporalOwn(float2 uv, float3 current, float z, float2 prevUV, float prevZ) {
    float4 history = tex2Dlod(s1, float4(prevUV, 0, 0));
    float error = any(prevUV < 0.0) || any(prevUV > 1.0) ? 1.0 : abs(history.a - prevZ) / max(prevZ, 0.1);
    if (error > 0.03) {
        float4 still = tex2Dlod(s1, float4(uv, 0, 0));
        float stillError = abs(still.a - z) / max(z, 0.1);
        if (stillError < error) {
            history = still;
            error = stillError;
        }
    }
    float2 q = u_Screen.zw * 4.0; // quarter res
    float3 m1 = current, m2 = current * current;
    static const float2 ring[8] = {float2(2, 0), float2(-2, 0), float2(0, 2), float2(0, -2),
                                   float2(2, 2), float2(-2, 2), float2(2, -2), float2(-2, -2)};
    [unroll] for (int k = 0; k < 8; k++) {
        float3 c = tex2Dlod(s0, float4(uv + ring[k] * q, 0, 0)).rgb;
        m1 += c;
        m2 += c * c;
    }
    m1 /= 9.0;
    float3 sigma = sqrt(max(m2 / 9.0 - m1 * m1, 0.0));
    float3 lo = min(m1 - sigma * 2.0, current) - 0.01, hi = max(m1 + sigma * 2.0, current) + 0.01;
    history.rgb = clamp(history.rgb, lo, hi);
    float weight = lerp(0.06, 1.0, smoothstep(0.03, 0.1, error));
    return float4(lerp(history.rgb, current, weight), z);
}

// GI history: s0 = this frame's GI (blurred), s1 = history (rgb, view z), s2 = half
// normal/depth, u_Pass0.x = history valid, u_Pass0.y = TAA off (its own clamp, giTemporalOwn).
// Moving surfaces and disocclusions start over.
float4 PS_GITemporal(float2 uv : TEXCOORD0) : COLOR0 {
    float3 current = tex2Dlod(s0, float4(uv, 0, 0)).rgb;
    float z = tex2Dlod(s2, float4(uv, 0, 0)).w;
    if (u_Pass0.x < 0.5 || z >= SKY_Z) return float4(current, z);
    float prevZ;
    float2 prevUV = reproject(worldPosition(viewPosition(uv, z)), prevZ);
    if (u_Pass0.y > 0.5) return giTemporalOwn(uv, current, z, prevUV, prevZ);
    if (any(prevUV < 0.0) || any(prevUV > 1.0)) return float4(current, z);
    float4 history = tex2Dlod(s1, float4(prevUV, 0, 0));
    float error = abs(history.a - prevZ) / max(prevZ, 0.1);
    float weight = lerp(0.1, 1.0, smoothstep(0.03, 0.1, error));
    // The history may only hold what this frame's neighbourhood could: the car's coloured
    // bounce light moves with the car, but the road it fell on stays - without the clamp it
    // was left behind as a trail.
    float2 t = u_Screen.zw * 2.0; // half res
    float3 lo = current, hi = current;
    [unroll] for (int k = 0; k < 4; k++) {
        float2 o = k == 0 ? float2(t.x, 0) : (k == 1 ? float2(-t.x, 0) : (k == 2 ? float2(0, t.y) : float2(0, -t.y)));
        float3 n = tex2Dlod(s0, float4(uv + o * 1.5, 0, 0)).rgb;
        lo = min(lo, n);
        hi = max(hi, n);
    }
    float3 margin = (hi - lo) * 0.25 + 0.01;
    history.rgb = clamp(history.rgb, lo - margin, hi + margin);
    return float4(lerp(history.rgb, current, weight), z);
}

// AO and sun shadows over frames (half res), without TAA too: PS_OcclusionShadow's noise turns every
// frame for this pass only, here the frames are averaged, so the grain on the ground around the car
// (the static noise the blur could not reach at the car's edge) goes. The car has no motion vectors:
// its shadow on the road would trail behind it, so the history is held to the range this frame's
// neighbourhood shows, the current frame keeps a fair share, and where the depth jumps (the car's
// silhouette) or the reprojected depth disagrees, only the current frame counts.
//   s0 = AO/shadow (blurred, this frame), s1 = history (rgb, view z in a), s2 = half normal/depth,
//   u_Pass0.x = history valid, u_Pass0.y = least share of this frame. out = rgb, view z.
float4 PS_AOTemporal(float2 uv : TEXCOORD0) : COLOR0 {
    float3 current = tex2Dlod(s0, float4(uv, 0, 0)).rgb;
    float4 nd = tex2Dlod(s2, float4(uv, 0, 0));
    float z = nd.w;
    if (u_Pass0.x < 0.5 || z >= SKY_Z) return float4(current, z);
    float prevZ;
    float2 prevUV = reproject(worldPosition(viewPosition(uv, z)), prevZ);
    if (any(prevUV < 0.0) || any(prevUV > 1.0)) return float4(current, z);
    float4 history = tex2Dlod(s1, float4(prevUV, 0, 0));
    float error = abs(history.a - prevZ) / max(prevZ, 0.1);
    // The cross around it in this frame: its range (the clamp) and how far the depth jumps (an edge:
    // the car). Two pixels out: the blur before made neighbours alike.
    float2 t = u_Screen.zw * 2.0; // half res
    float3 lo = current, hi = current;
    float jump = 0.0;
    [unroll] for (int k = 0; k < 4; k++) {
        float2 o = k == 0 ? float2(2, 0) : (k == 1 ? float2(-2, 0) : (k == 2 ? float2(0, 2) : float2(0, -2)));
        float2 suv = uv + o * t;
        float3 c = tex2Dlod(s0, float4(suv, 0, 0)).rgb;
        lo = min(lo, c);
        hi = max(hi, c);
        jump = max(jump, abs(tex2Dlod(s2, float4(suv, 0, 0)).w - z) / z);
    }
    float3 margin = (hi - lo) * 0.15 + 0.01;
    history.rgb = clamp(history.rgb, lo - margin, hi + margin);
    float weight = max(u_Pass0.y, smoothstep(0.02, 0.06, error));
    weight = max(weight, smoothstep(0.03, 0.1, jump));
    return float4(lerp(history.rgb, current, weight), z);
}

// ---------------------------------------------------------------------------------
// Sky helpers
// ---------------------------------------------------------------------------------
float3 sunScatter(float3 rd, float strength) {
    float mu = dot(rd, u_SunWorld.xyz);
    float mie = henyeyGreenstein(mu, 0.7) * 0.3 + henyeyGreenstein(mu, 0.25) * 0.4;
    return u_SunColor.rgb * mie * strength;
}


// =================================================================================
// Custom skies (sky mode 1-4). Everything works on the world-space view direction.
// =================================================================================
float hash13(float3 p) {
    p = frac(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return frac((p.x + p.y) * p.z);
}

float noise3(float3 p) {
    float3 i = floor(p), f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float n000 = hash13(i), n100 = hash13(i + float3(1, 0, 0));
    float n010 = hash13(i + float3(0, 1, 0)), n110 = hash13(i + float3(1, 1, 0));
    float n001 = hash13(i + float3(0, 0, 1)), n101 = hash13(i + float3(1, 0, 1));
    float n011 = hash13(i + float3(0, 1, 1)), n111 = hash13(i + float3(1, 1, 1));
    return lerp(lerp(lerp(n000, n100, f.x), lerp(n010, n110, f.x), f.y),
                lerp(lerp(n001, n101, f.x), lerp(n011, n111, f.x), f.y), f.z);
}

float fbm(float3 p) {
    float v = 0.0, a = 0.5;
    [loop] for (int i = 0; i < 5; i++) {
        v += a * noise3(p);
        p = p * 2.03 + 17.1;
        a *= 0.5;
    }
    return v;
}

float3 rotateY(float3 v, float a) {
    float c = cos(a), s = sin(a);
    return float3(c * v.x - s * v.z, v.y, s * v.x + c * v.z);
}

// Point stars on a 3D grid, anti-aliased, with gentle twinkle. Each star covers at least
// a pixel or two (smaller ones flicker away under TAA), the brightest get a glow.
float3 stars(float3 rd, float density) {
    float3 sum = 0;
    [loop] for (int layer = 0; layer < 3; layer++) {
        float scale = layer == 0 ? 70.0 : (layer == 1 ? 160.0 : 340.0);
        // Fewer and dimmer than before, the big ones most (a natural night, not a planetarium: my
        // screens 190, 232, 234 against the game's own night in 189 and 233).
        float chance = layer == 0 ? 0.02 : (layer == 1 ? 0.05 : 0.065);
        float3 p = rd * scale;
        float3 cell = floor(p);
        float h = hash13(cell + layer * 71.0);
        if (h > 1.0 - chance * density) {
            float3 center = cell + 0.5 + (float3(hash13(cell + 3.1), hash13(cell + 5.7), hash13(cell + 9.3)) - 0.5) * 0.6;
            float d = length(p - center);
            float size = layer == 0 ? 0.07 : (layer == 1 ? 0.16 : 0.15);
            float b = smoothstep(size, 0.0, d) * (layer == 0 ? 8.0 : (layer == 1 ? 4.0 : 2.2));
            if (layer == 0) b += exp(-d * 30.0) * 0.35; // glow of the bright ones (feeds the bloom)
            float twinkle = 0.85 + 0.15 * sin(u_Proj2.z * (2.0 + h * 5.0) + h * 40.0);
            float t = frac(h * 91.7);
            float3 tint = t < 0.3 ? float3(0.7, 0.8, 1.0) : (t < 0.8 ? float3(1, 1, 1) : float3(1.0, 0.8, 0.6));
            sum += tint * b * twinkle;
        }
    }
    return sum;
}

// Milky way: a dusty band of glowing gas along a great circle.
// 2.0: smooth gas read as smoke, not as a milky way: a band in front of the night sky over the flags,
// grey with a brown bulge, brighter than the sky around it by a factor of five after the night
// exposure (my screen 199). A real one is made of faint stars: the band is now grainy (star clouds in
// two sizes), about a third as bright, cold grey-blue all along (the bulge was warm), and the faint red
// nebulae are half as strong.
float3 galaxy(float3 rd, uniform bool grainy) {
    float3 bandNormal = normalize(float3(0.35, 0.55, 0.76));
    float band = dot(rd, bandNormal);
    float core = exp(-band * band * 18.0);
    float wide = exp(-band * band * 4.0);
    float gas = fbm(rd * 5.0 + 3.0);
    float dust = smoothstep(0.45, 0.75, fbm(rd * 9.0 - 7.0));
    float3 axis = normalize(cross(bandNormal, float3(0, 1, 0)));
    float bulge = pow(saturate(dot(rd, axis) * 0.5 + 0.5), 6.0);
    float3 col = lerp(float3(0.55, 0.62, 0.8), float3(0.74, 0.78, 0.86), gas);
    col = lerp(col, float3(0.84, 0.85, 0.88), bulge);
    // Not under Ring World (grainy false): its shader went past the 3900-slot check, the band stays
    // smooth there.
    float grain = 1.0;
    if (grainy) {
        grain = noise3(rd * 70.0) * 0.6 + noise3(rd * 160.0 + 5.0) * 0.4;
        grain = 0.2 + 1.6 * grain * grain;
    }
    float3 g = col * (core * (0.0022 + gas * 0.0105) * (1.0 + bulge * 0.6) * grain + wide * 0.0005);
    g *= 1.0 - dust * core * 0.75;
    // Faint nebula clouds elsewhere: hardly there, a dim red and a dim blue (were a purple veil).
    float neb = pow(fbm(rd * 2.5 + 11.0), 3.0);
    g += float3(0.35, 0.12, 0.12) * neb * 0.006 + float3(0.1, 0.18, 0.35) * pow(fbm(rd * 3.0 - 5.0), 4.0) * 0.015;
    return g;
}

// Orion (2.0): the constellation as it is in the sky, its seven bright stars and Meissa at their real
// places (right ascension and declination, about the belt), the Orion nebula under the belt and a
// faint red arc of Barnard's loop around them. Drawn here, not from a photo. Low in the south-west, it
// turns with the sky (SkyRotation).
static const float4 kOrion[8] = {
    // x: degrees east of the belt's middle (RA, times cos dec), y: degrees north, z: magnitude, w: colour (0 blue .. 1 orange)
    float4(4.7, 8.6, 0.5, 1.0),    // Betelgeuse
    float4(-5.36, -7.0, 0.13, 0.0), // Rigel
    float4(-2.74, 7.55, 1.64, 0.15), // Bellatrix
    float4(2.86, -8.47, 2.07, 0.1), // Saiph
    float4(1.14, -0.74, 1.77, 0.1), // Alnitak
    float4(0.0, 0.0, 1.69, 0.1),   // Alnilam
    float4(-1.05, 0.9, 2.23, 0.1), // Mintaka
    float4(-0.27, 11.13, 3.4, 0.2), // Meissa (the head)
};

float3 orion(float3 rd) {
    float3 centre = normalize(rotateY(float3(-0.55, 0.36, 0.56), u_Sky.z)); // about 25 degrees up: in view over the stands
    float3 ex = normalize(cross(float3(0, 1, 0), centre));
    float3 ey = cross(centre, ex);
    float3 local = float3(dot(rd, ex), dot(rd, ey), dot(rd, centre));
    if (local.z < 0.9) return 0; // farther than ~25 degrees from it
    float2 deg = local.xy / local.z * 57.29578;
    float3 sum = 0;
    [loop] for (int i = 0; i < 8; i++) {
        float4 st = kOrion[i];
        float d = length(deg - st.xy);
        float b = pow(10.0, -0.4 * st.z);
        float3 tint = lerp(float3(0.75, 0.85, 1.0), float3(1.0, 0.72, 0.45), st.w);
        sum += tint * b * (exp(-d * d * 180.0) * 10.0 + exp(-d * 9.0) * 0.05);
    }
    // The Orion nebula (M42), 4 degrees under the belt: a small glowing cloud, pink with a pale core.
    float2 m42 = deg - float2(-0.22, -4.19);
    float neb = exp(-dot(m42, m42) * 1.4);
    sum += float3(0.85, 0.42, 0.55) * neb * 0.05 + float3(0.7, 0.9, 1.0) * exp(-dot(m42, m42) * 12.0) * 0.04;
    // Barnard's loop: a faint red arc about 8 degrees from the belt, on its eastern side.
    float r = length(deg - float2(0.5, -1.0));
    float arc = exp(-(r - 8.5) * (r - 8.5) * 0.9) * smoothstep(-1.0, 3.0, deg.x) * (0.6 + 0.4 * fbm(rd * 40.0));
    sum += float3(0.6, 0.1, 0.12) * arc * 0.012;
    return sum * saturate(u_Sky2.y);
}

// The sky environment for the reflections (skyPass) is a 512 map: stars in it were big blurry
// squares in the sea seen from high above (my screen 196). It carries the smooth sky only; the
// water gets its own fine glints (the lighting pass) and on screen the sky's sharp pixels.
static bool g_skyEnv = false;

float3 spaceBackground(float3 rd, uniform bool grainy) {
    // 2.0: a darker, nearly black night (it was a blue-violet glow) and Orion.
    // The night's own glow rises toward the horizon (airglow): a flat black down to it looked painted.
    float3 c = galaxy(rd, grainy) * 1.8 + float3(0.0015, 0.0022, 0.0045) * (1.0 + 3.0 * exp(-max(rd.y, 0.0) * 5.0));
    if (!g_skyEnv) c += stars(rd, u_Sky2.y) + orion(rd);
    return c;
}

// Shooting stars: every few seconds one streaks across the upper sky.
float3 meteors(float3 rd, float amount) {
    float3 sum = 0;
    if (g_skyEnv) return sum; // a thin streak, smeared in the 512 environment
    float t = u_Proj2.z / 2.7;
    [loop] for (int k = 0; k < 2; k++) {
        float slot = floor(t + k * 0.5) - k * 0.5;
        float age = (t - slot) * 2.7;                       // seconds since this slot began
        float h1 = hash12(float2(slot, 1.7 + k)), h2 = hash12(float2(slot, 9.3 + k)), h3 = hash12(float2(slot, 4.1 + k));
        if (h3 > 0.6 || age > 0.9) continue;
        float az = h1 * 6.2832, el = 0.35 + h2 * 0.6;
        float3 start = float3(sin(az) * cos(el), sin(el), cos(az) * cos(el));
        float3 dir = normalize(cross(start, float3(cos(az + 1.3), 0.4 - h2, sin(az + 1.3))));
        float travel = age * 0.45;                           // radians per second
        float3 head = normalize(start + dir * travel);
        // Distance to the trail segment behind the head (small angles: plane approximation).
        float3 v = rd - head;
        float along = -dot(v, dir);
        float across = length(v + dir * along);
        float trail = saturate(along / 0.12);
        float fade = smoothstep(0.0, 0.1, age) * smoothstep(0.9, 0.5, age);
        float glow = smoothstep(0.0015, 0.0, across) * (along > 0.0 ? 1.0 - trail : 0.0) * step(-0.002, along);
        sum += float3(0.85, 0.9, 1.0) * glow * fade * 4.0;
    }
    return sum * amount;
}

// Frame around a sky direction: x = right, y = up, z = forward.
float3x3 skyFrame(float3 f) {
    float3 r = normalize(cross(float3(0, 1, 0), f));
    return float3x3(r, cross(f, r), f);
}

float3 blackHoleDirection() {
    return u_BlackHole.xyz;
}

// Accretion disk emission where a light ray crosses the disk plane.
//   x: crossing point (units of the Schwarzschild radius), dir: ray direction there,
//   n/e1/e2: disk frame. Returns rgb emission and opacity.
float4 diskSample(float3 x, float3 dir, float3 n, float3 e1, float3 e2) {
    const float inner = 3.0, outer = 11.0;
    float r = length(x);
    if (r < inner * 0.9 || r > outer) return 0;
    float phi = atan2(dot(x, e2), dot(x, e1));
    // The gas orbits towards +phi (the way the beaming below says it moves), the inner edge
    // faster (Kepler). Turned on for good, the pattern would wind up tighter every second
    // until it only flickered; instead two layers each wind up for a few seconds and start
    // over, fading into each other (flow-map style), so the streaks keep flowing.
    const float period = 6.0;
    float omega = 0.7 * pow(inner / r, 1.5);
    float cycle = u_Proj2.z / period;
    float gas = 0.0, weightSum = 0.0, weightSq = 0.0;
    [unroll] for (int layer = 0; layer < 2; layer++) {
        float c = cycle + layer * 0.5;
        float phase = frac(c);
        float w = 1.0 - abs(phase * 2.0 - 1.0);     // 0 when the layer starts over
        float a = phi - omega * phase * period + log(r) * 1.2;
        float seed = floor(c) * 7.31 + layer * 3.7;  // a fresh pattern each round
        // Filaments: long arcs along the orbit (low frequency around it), thin across it.
        float3 q = float3(cos(a) * 1.6, sin(a) * 1.6, r * 3.2 + seed);
        float n = noise3(q) * 0.6 + noise3(q * float3(2.3, 2.3, 2.9) + 5.0) * 0.4;
        gas += n * w;
        weightSum += w;
        weightSq += w * w;
    }
    // Keep the contrast while the layers fade (an even mix would be greyer: it pulsed).
    gas = 0.5 + (gas - 0.5 * weightSum) / sqrt(max(weightSq, 1e-3));
    // Bright gas with dark lanes between the filaments: the lanes are what shows the flow.
    float density = saturate(lerp(0.3, 1.1, smoothstep(0.2, 0.8, gas)));
    density *= smoothstep(inner * 0.9, inner * 1.15, r) * smoothstep(outer, outer * 0.55, r);

    // Temperature falls off outward: white-hot inside, deep orange at the rim.
    float heat = pow(inner / r, 1.6);
    float3 col = lerp(float3(1.0, 0.45, 0.15), float3(1.0, 0.9, 0.78), saturate(heat * 1.6 + 0.15));
    col = lerp(col, float3(0.85, 0.9, 1.0), saturate(heat - 0.75) * 1.5);
    // Relativistic beaming: the side orbiting towards the camera is much brighter.
    float v = min(sqrt(0.5 / max(r - 1.0, 0.5)), 0.7);
    float3 orbit = normalize(cross(n, x));
    float g = sqrt(1.0 - v * v) / (1.0 - v * dot(orbit, -dir));
    float beaming = clamp(g * g * g, 0.12, 3.5);
    float redshift = sqrt(saturate(1.0 - 1.0 / r));
    // White-hot and far brighter than anything else in the sky: it feeds a big bloom.
    float3 emission = col * (0.6 + heat * 5.5) * beaming * redshift;
    return float4(emission * density, saturate(density * 1.4));
}

// Black hole after Interstellar's Gargantua: light rays are traced through Schwarzschild
// space-time, so the shadow, the photon ring and the disk lensed over and under the hole
// all come out of the bending itself.
//   bh = direction of the hole, dist = camera distance in Schwarzschild radii (size).
float3 blackHoleSky(float3 rd, float3 bh, float dist, uniform bool grainy) {
    float3x3 frame = skyFrame(bh);
    float cosA = dot(rd, bh);
    float angle = acos(clamp(cosA, -1.0, 1.0));
    // Disk plane: almost edge-on, the camera slightly above it, a little rolled.
    float3 n = normalize(frame[1] * cos(0.09) - frame[2] * sin(0.09) + frame[0] * 0.06);
    float3 e1 = normalize(cross(n, frame[2]));
    float3 e2 = cross(n, e1);

    float3 col = 0;
    float alpha = 0.0;
    float closest = 1e4;
    float3 outDir;
    // The star background is looked up once, at the end, in the bent direction (each copy of
    // it costs hundreds of instruction slots).
    float background = 1.0;
    const float traceRadius = 26.0;
    // Close up (camera inside the trace sphere) every ray is traced from the camera.
    bool inside = dist < traceRadius;
    float cone = inside ? 4.0 : asin(min(traceRadius / dist, 0.99));
    if (dist > 0.0 && angle < cone) {
        // Straight to the trace sphere, then integrate the bent ray inside it.
        float3 p = -bh * dist;
        if (!inside) {
            float b = dot(p, rd);
            float c = dot(p, p) - traceRadius * traceRadius;
            p += rd * (-b - sqrt(max(b * b - c, 0.0)));
        }
        float3 v = rd;
        float3 h = cross(p, v);
        float h2 = dot(h, h);
        bool captured = false;
        [loop] for (int i = 0; i < 220; i++) {
            float r = length(p);
            closest = min(closest, r);
            float dt = clamp(0.06 * r, 0.02, 1.5);
            float3 prev = p;
            v += -1.5 * h2 * p / pow(r, 5.0) * dt;
            p += v * dt;
            float s0 = dot(prev, n), s1 = dot(p, n);
            if (s0 * s1 < 0.0 && alpha < 0.99) {
                float3 x = lerp(prev, p, s0 / (s0 - s1));
                float4 d = diskSample(x, normalize(v), n, e1, e2);
                col += (1.0 - alpha) * d.rgb;
                alpha += (1.0 - alpha) * d.a;
            }
            if (r < 1.0 || alpha > 0.99) { captured = true; break; }
            if (r > traceRadius && dot(p, v) > 0.0) break;
            if (i == 219) captured = true;
        }
        outDir = normalize(v);
        // Bending accumulated outside the trace sphere (straight-line approximation).
        float impact = dist * sin(angle);
        float outside = 2.0 / max(impact, 1.0) * (1.0 - sqrt(max(1.0 - impact * impact / (traceRadius * traceRadius), 0.0)));
        outDir = normalize(outDir + normalize(bh - outDir * dot(outDir, bh) + 1e-5) * outside);
        background = captured ? 0.0 : 1.0 - alpha;
        // Photon ring: light that circled the hole, a thin sharp line around the shadow.
        if (!captured) col += float3(1.0, 0.92, 0.82) * exp(-abs(closest - 2.65) * 9.0) * 1.6 * (1.0 - alpha);
    } else {
        // Weak field: background bent toward the hole by 2 rs / b. No hole (dist = 0): none.
        float deflect = dist > 0.0 ? 2.0 / (dist * max(sin(angle), 1e-4)) : 0.0;
        outDir = deflect > 0.0 ? normalize(rd + normalize(bh - rd * cosA + 1e-5) * deflect) : rd;
    }
    col += background * spaceBackground(outDir, grainy);
    if (dist <= 0.0) return col;
    // Soft glow of the inner disk scattered around the hole (feeds the bloom).
    // Light of the inner disk scattered around the hole: a tight hot glow and a wide halo
    // that spills into the sky (it is a light source, not a sticker).
    float glow = exp(-angle * dist / 9.0) * smoothstep(2.3, 3.4, angle * dist);
    float halo = exp(-angle * dist / 45.0);
    return col + float3(1.0, 0.78, 0.55) * (glow * 0.5 + halo * 0.06);
}

// ---------------------------------------------------------------------------------
// Ring world (sky mode 5, after IterationT): a gas giant fills part of the sky, its rings
// sweep over the stadium, moons hang in the distance and a black hole sits far away.
// Units: planet radius = 1, camera at the origin. Lit by the game's sun.
// ---------------------------------------------------------------------------------
float3 dirFromAngles(float azimuth, float elevation) {
    return float3(sin(azimuth) * cos(elevation), sin(elevation), cos(azimuth) * cos(elevation));
}

// Cloud bands of the planet. lat = -1..1 along the spin axis, lon = longitude (rad).
float wrapAngle(float a) { return a - 6.2831853 * floor(a / 6.2831853 + 0.5); }

float3 planetAlbedo(int type, float lat, float lon) {
    float t = u_Proj2.z * 0.004;
    // The planet turns, and neighbouring bands drift against each other (Jupiter's jets):
    // the turbulent band edges shear while it turns. The bands themselves follow latitude
    // only, so without the jets the turning would hardly show.
    // A turn in about two minutes: slow and stately, but you see it move.
    float turn = u_Proj2.z * 0.05;
    float jet = sin(lat * 15.0) * 0.035;
    float lonW = lon + turn + u_Proj2.z * jet;
    float cl = sqrt(saturate(1.0 - lat * lat));
    float3 q = float3(cos(lonW) * cl, lat, sin(lonW) * cl);   // point on the sphere, for turbulence
    // Storms ride their own band (the Great Red Spot sits in a westward jet).
    float spotLon = lon + turn + u_Proj2.z * sin(-0.38 * 15.0) * 0.035;
    // Turbulent band edges: the latitude is warped by noise.
    float warp = (noise3(q * 4.0 + float3(t, 0, 0)) - 0.5) * 0.09 + (noise3(q * 11.0 - float3(0, t, 0)) - 0.5) * 0.035;
    float l = lat + warp;
    float bands = noise3(float3(l * 9.0, 0.5, 1.5)) * 0.65 + noise3(float3(l * 27.0, 3.5, 0.5)) * 0.35;
    float fine = noise3(float3(l * 70.0, 2.0, 0.0) + float3(0.0, q.x, q.z) * 0.4);
    float3 col;
    if (type == 1) {
        // Jupiter: cream zones, brown and rust belts, the Great Red Spot.
        col = lerp(float3(0.55, 0.36, 0.24), float3(0.95, 0.88, 0.76), smoothstep(0.35, 0.65, bands));
        col = lerp(col, float3(0.78, 0.5, 0.32), smoothstep(0.55, 0.8, fine) * 0.35);
        float2 spot = float2(wrapAngle(spotLon - 1.2) * 0.55, (lat + 0.38) * 2.2);
        float swirl = noise3(float3(spot * 6.0, t * 3.0));
        float oval = smoothstep(0.32, 0.18, length(spot) + (swirl - 0.5) * 0.08);
        col = lerp(col, float3(0.8, 0.38, 0.24), oval * 0.85);
    } else if (type == 2) {
        // Ice giant: deep blue with faint bands, white methane streaks and a dark storm.
        col = lerp(float3(0.13, 0.27, 0.72), float3(0.32, 0.52, 0.92), smoothstep(0.3, 0.7, bands));
        float streak = smoothstep(0.72, 0.9, noise3(float3(l * 40.0, 7.0, 0.0) + float3(0.0, q.x, q.z) * 3.0));
        col = lerp(col, float3(0.9, 0.95, 1.0), streak * 0.6);
        float2 spot = float2(wrapAngle(spotLon + 0.8) * 0.6, (lat + 0.25) * 2.4);
        col *= 1.0 - smoothstep(0.22, 0.12, length(spot)) * 0.55;
    } else if (type == 3) {
        // Exotic: violet and rose bands with teal storms.
        col = lerp(float3(0.42, 0.22, 0.62), float3(0.9, 0.6, 0.82), smoothstep(0.3, 0.7, bands));
        col = lerp(col, float3(0.25, 0.7, 0.75), smoothstep(0.6, 0.85, fine) * 0.4);
    } else {
        // Saturn: pale gold, low-contrast bands, a bluish pole.
        col = lerp(float3(0.78, 0.66, 0.45), float3(0.97, 0.9, 0.72), smoothstep(0.25, 0.75, bands));
        col = lerp(col, float3(0.88, 0.8, 0.62), fine * 0.25);
        col = lerp(col, float3(0.56, 0.64, 0.7), smoothstep(0.78, 0.95, abs(lat)));
    }
    return col;
}

float3 ringColor(int type) {
    if (type == 1) return float3(0.75, 0.62, 0.5);
    if (type == 2) return float3(0.62, 0.72, 0.85);
    if (type == 3) return float3(0.7, 0.85, 1.0);
    return float3(0.93, 0.84, 0.68);
}

// Ring particle density at radius rr (planet radii); x = position in the ring plane,
// near = 0..1 how close the camera is (close up the rings break into clumps), foot = size of
// a pixel on the ring in planet radii (fine grooves only where they are bigger than a pixel).
float ringDensity(int type, float rr, float2 x, float near, float foot) {
    float inner = 1.3, outer = type == 2 ? 2.0 : 2.45;
    if (rr < inner || rr > outer) return 0.0;
    float bands = 0.5 + 0.5 * noise3(float3(rr * 42.0, 0.0, 0.0)) * noise3(float3(rr * 11.0, 3.0, 0.0));
    // Thousands of thin ringlets: crisp grooves instead of soft bands.
    bands *= lerp(1.0, 0.45 + 0.9 * smoothstep(0.25, 0.75, noise3(float3(rr * 300.0, 5.1, 0.7))), saturate(1.0 - foot * 300.0) * 0.6);
    bands *= lerp(1.0, 0.6 + 0.8 * noise3(float3(rr * 1100.0, 2.3, 8.1)), saturate(1.0 - foot * 1100.0) * 0.5);
    float d = bands * smoothstep(inner, inner + 0.06, rr) * smoothstep(outer, outer - 0.12, rr);
    d *= 1.0 - 0.92 * smoothstep(0.02, 0.0, abs(rr - (inner + outer) * 0.5 - 0.17)); // Cassini division
    d *= lerp(0.45, 1.0, smoothstep(1.55, 1.65, rr));                                 // faint inner ring
    // Close up: ringlets with gaps between them, and clumps of ice.
    float ringlets = noise3(float3(rr * 160.0, 0.3, 2.1));
    d *= lerp(1.0, smoothstep(0.2, 0.7, ringlets) * 0.85 + 0.15, near);
    d *= lerp(1.0, 0.55 + 0.6 * noise3(float3(rr * 520.0, 1.7, 4.2)), near);
    d *= lerp(1.0, 0.6 + 0.6 * noise3(float3(x * 600.0, rr * 300.0)), near * 0.3);
    if (type == 1) d *= 0.7;  // Jupiter: dusty rings
    if (type == 2) d *= 0.5;  // ice giant: thin rings
    return saturate(d);
}

// Direction (xyz) and light strength (w) of the black hole of the current sky, if any.
float4 blackHoleLight() {
    int mode = (int)(u_Sky.x + 0.5);
    if (u_BlackHole.w <= 0.0) return 0;
    if (mode == 3) return float4(blackHoleDirection(), saturate(u_BlackHole.w * 0.45));
    if (mode == 5) return float4(blackHoleDirection(), saturate(u_BlackHole.w * 0.25));
    return 0;
}

// Ringed gas giant (sky detail for the space skies). Returns rgb and coverage.
float4 ringedPlanet(float3 rd, float3 light, float3 dir) {
    float size = u_Sky2.w;
    if (size <= 0.0) return 0;
    float radius = sin(0.16 * size);
    float3 center = dir;                          // planet at distance 1
    float3 ringN = normalize(float3(0.18, 1.0, -0.12));
    float3 toC = center;

    // Sphere.
    float b = dot(rd, toC);
    float c = dot(toC, toC) - radius * radius;
    float disc = b * b - c;
    float tPlanet = disc > 0.0 ? b - sqrt(disc) : 1e9;
    // Ring plane through the centre.
    float denom = dot(rd, ringN);
    float tRing = abs(denom) > 1e-5 ? dot(center, ringN) / denom : -1.0;

    float4 result = 0;
    if (tRing > 0.0 && tRing < tPlanet) {
        float3 x = rd * tRing - center;
        float rr = length(x) / radius;
        if (rr > 1.22 && rr < 2.3) {
            float bands = 0.55 + 0.45 * noise3(float3(rr * 38.0, 0.0, 0.0)) * noise3(float3(rr * 9.0, 3.0, 0.0));
            float density = bands * smoothstep(1.22, 1.3, rr) * smoothstep(2.3, 2.15, rr);
            density *= 1.0 - 0.9 * smoothstep(0.015, 0.0, abs(rr - 1.95));       // Cassini division
            density *= lerp(0.55, 1.0, smoothstep(1.5, 1.6, rr));                // fainter C ring
            // Planet shadow across the rings.
            float3 wp = rd * tRing;
            float lb = dot(light, center - wp);
            float lc = dot(center - wp, center - wp) - radius * radius;
            float shadow = (lb > 0.0 && lb * lb - lc > 0.0) ? 0.08 : 1.0;
            int type = (int)(u_Planet.x + 0.5);
            density *= type == 1 ? 0.7 : (type == 2 ? 0.6 : 1.0);
            float3 ringCol = ringColor(type) * (0.35 + 0.65 * abs(dot(light, ringN))) * shadow;
            result = float4(ringCol * 0.7 * density, density * 0.85);
        }
    }
    if (tPlanet < 1e8 && (result.a < 0.999)) {
        float3 x = rd * tPlanet;
        float3 nrm = normalize(x - center);
        float lat = dot(nrm, ringN);
        float3 e1 = normalize(cross(ringN, float3(0.3, 0.1, 0.9)));
        float lon = atan2(dot(nrm, cross(ringN, e1)), dot(nrm, e1));
        float3 albedo = planetAlbedo((int)(u_Planet.x + 0.5), lat, lon);
        float ndl = dot(nrm, light);
        float lit = smoothstep(-0.08, 0.35, ndl);
        // Shadow of the rings on the planet.
        float denomL = dot(light, ringN);
        float tl = abs(denomL) > 1e-4 ? dot(center - x, ringN) / denomL : -1.0;
        float rs = tl > 0.0 ? length(x + light * tl - center) / radius : 0.0;
        float ringShadow = (rs > 1.25 && rs < 2.3) ? 0.35 : 1.0;
        float limb = pow(saturate(dot(nrm, -rd)), 0.35);
        float3 planet = albedo * (lit * ringShadow * 0.8 * limb + 0.01);
        result.rgb += (1.0 - result.a) * planet;
        result.a = 1.0;
    }
    return result;
}

// Small rocky moon (direction, angular radius): colour and coverage.
float4 moon(float3 rd, float3 dir, float radius, float3 light, float3 tint) {
    float b = dot(rd, dir);
    float disc = b * b - (1.0 - radius * radius);
    if (disc <= 0.0 || b <= 0.0) return 0;
    float3 x = rd * (b - sqrt(disc));
    float3 nrm = normalize(x - dir);
    float craters = noise3(nrm * 9.0) * 0.6 + noise3(nrm * 23.0) * 0.4;
    float3 albedo = tint * (0.55 + 0.45 * craters);
    return float4(albedo * (saturate(dot(nrm, light)) * 0.9 + 0.012), smoothstep(0.0, radius * radius * 0.08, disc));
}

float3 ringWorldSky(float3 rd) {
    int type = (int)(u_Planet.x + 0.5);
    float3 sun = u_SunWorld.xyz;
    if (u_SunView.w < 0.5 || sun.y < -0.3) sun = normalize(float3(0.5, 0.35, -0.8)); // no usable game sun

    // Background: stars, galaxy and a small, far black hole (with its lensing).
    // (No black hole: distance 0, just the stars - one copy of the background either way.)
    float3 col = blackHoleSky(rd, blackHoleDirection(), u_BlackHole.w > 0.0 ? 70.0 / (u_BlackHole.w * 0.55) : 0.0, false);
    // The sun as a star (with a black hole, the hole is the light).
    if (u_BlackHole.w <= 0.0) {
        float mu = dot(rd, sun);
        col += u_SunColor.rgb * (smoothstep(0.99955, 0.9998, mu) * 6.0 + pow(saturate(mu), 300.0) * 0.6 + pow(saturate(mu), 20.0) * 0.03);
    }

    // Moons.
    float4 m1 = moon(rd, normalize(rotateY(float3(-0.75, 0.38, -0.3), u_Sky.z)), 0.022, sun, float3(0.8, 0.78, 0.74));
    col = lerp(col, m1.rgb, m1.a);
    float4 m2 = moon(rd, normalize(rotateY(float3(0.2, 0.55, -0.9), u_Sky.z)), 0.009, sun, float3(0.85, 0.7, 0.55));
    col = lerp(col, m2.rgb, m2.a);

    // Planet placement.
    //   View 0: the classic distant view of a ringed planet, from above the rings.
    //   View 1: just outside the rings, a little below them - the lit rings rise from the
    //           planet and sweep over the stadium.
    //   View 2: on the rings - floating just above them, the banded ring plane stretches
    //           to the horizon and rises over the stadium on one side.
    if (u_Sky2.w <= 0.0) return col; // no planet
    int view = (int)(u_Planet.y + 0.5);
    float3 dir = dirFromAngles(u_Planet.z, u_Planet.w);
    float size = max(u_Sky2.w, 0.3);
    float dist = (view == 2 ? 2.8 : (view == 1 ? 2.6 : 5.5)) / size;
    float3 center = dir * dist;
    float3 side = normalize(cross(float3(0, 1, 0), dir));
    float3 inPlane, ringN;
    if (view == 0) {
        // The ring plane contains the planet direction and leans over the sky.
        inPlane = normalize(side * cos(0.32) + float3(0, 1, 0) * sin(0.32));
        ringN = normalize(cross(inPlane, dir));
        if (ringN.y < 0.0) ringN = -ringN;
        center -= ringN * (dist * 0.22 + dot(center, ringN)); // camera well above the rings
    } else {
        // Ring plane through the planet direction, rolled sideways so it crosses the view
        // diagonally. Next to the rings the camera is below them; on the rings it floats
        // just above the ring particles.
        float roll = view == 2 ? 0.35 : 0.45;
        float3 up = normalize(cross(dir, side));
        ringN = normalize(up * cos(roll) + side * sin(roll));
        inPlane = normalize(cross(dir, ringN));
        float offset = view == 2 ? -0.06 : 0.15; // > 0: plane above the camera
        center -= ringN * (dot(center, ringN) - offset);
    }
    float3 axis = normalize(ringN + dir * 0.05);
    // The planet's own star lights it from behind the viewer (a big gibbous planet, like in
    // IterationT) instead of the game's sun, which is often behind it. Seen from below the
    // rings, the star is below them too, so the side we look at is lit.
    sun = normalize(-dir * 0.55 + side * 0.65 + (view == 0 ? float3(0, 0.5, 0) : (view == 1 ? -ringN * 0.3 : ringN * 0.45)));

    // Planet sphere.
    float b = dot(rd, center);
    float disc = b * b - (dot(center, center) - 1.0);
    float tPlanet = (disc > 0.0 && b > 0.0) ? b - sqrt(disc) : 1e9;
    // Ring plane.
    float denom = dot(rd, ringN);
    float tRing = abs(denom) > 1e-6 ? dot(center, ringN) / denom : -1.0;

    float3 planetCol = 0;
    float planetA = 0.0;
    if (tPlanet < 1e8) {
        float3 x = rd * tPlanet;
        float3 nrm = normalize(x - center);
        float lat = dot(nrm, axis);
        float3 e1 = normalize(cross(axis, float3(0.3, 0.1, 0.9)));
        float lon = atan2(dot(nrm, cross(axis, e1)), dot(nrm, e1));
        float3 albedo = planetAlbedo(type, lat, lon);
        float ndl = dot(nrm, sun);
        float lit = smoothstep(-0.06, 0.4, ndl);
        // Shadow of the rings on the planet.
        float dl = dot(sun, ringN);
        float tl = abs(dl) > 1e-4 ? dot(center - x, ringN) / dl : -1.0;
        float3 sx = x + sun * tl - center;
        float ringShadow = tl > 0.0 ? 1.0 - ringDensity(type, length(sx), sx.xz, 0.0, 1.0) * 0.75 : 1.0;
        float rim = pow(1.0 - saturate(dot(nrm, -rd)), 3.0);
        float3 atmo = type == 2 ? float3(0.4, 0.6, 1.0) : (type == 3 ? float3(0.8, 0.5, 1.0) : float3(1.0, 0.85, 0.65));
        planetCol = albedo * (lit * ringShadow * 0.7 + 0.012) + atmo * rim * saturate(ndl + 0.3) * 0.35;
        planetA = smoothstep(0.0, 0.002 * dist, disc); // soft limb
    }
    float3 ringCol = 0;
    float ringA = 0.0;
    if (tRing > 0.0) {
        float3 x = rd * tRing - center;
        float rr = length(x);
        float2 px = float2(dot(x, inPlane), dot(x, dir));
        float foot = tRing * 2.0 / (abs(u_Proj.y) * u_Screen.y) / max(abs(denom), 0.02);
        float d = ringDensity(type, rr, px, saturate(1.0 - tRing / 1.2), foot);
        if (d > 0.0) {
            // Shadow of the planet on the rings.
            float3 wp = rd * tRing;
            float lb = dot(sun, center - wp);
            float lc = dot(center - wp, center - wp) - 1.0;
            float shadow = (lb > 0.0 && lb * lb - lc > 0.0) ? 0.06 : 1.0;
            // Lit side, or back-lit with forward scattering through the ring.
            bool litSide = dot(sun, ringN) * -denom > 0.0;
            float front = 0.35 + 0.65 * saturate(abs(dot(sun, ringN)) * 2.0);
            float forward = pow(saturate(dot(rd, sun)), 6.0) * 1.5;
            float near = saturate(1.0 - tRing / 1.2);
            ringCol = ringColor(type) * (litSide ? front : front * 0.35 + forward) * shadow * lerp(0.65, 0.8, near);
            ringA = d * lerp(0.9, 0.8, near);
        }
    }
    // Composite back to front.
    if (tRing > 0.0 && tRing < tPlanet) {
        col = lerp(lerp(col, planetCol, planetA), ringCol, ringA);
    } else {
        col = lerp(lerp(col, ringCol, ringA), planetCol, planetA);
    }
    return col;
}

// Aurora: a folded curtain line (level set of a warped noise field) sampled on stacked
// altitude slices. Many jittered slices blend into smooth vertical veils.
float noise2(float2 p) {
    float2 i = floor(p), f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash12(i), b = hash12(i + float2(1, 0)), c = hash12(i + float2(0, 1)), d = hash12(i + float2(1, 1));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

// footprint: size of a pixel in p units. Where the thin lines get smaller than a pixel they
// widen (keeping their average brightness): no moiré rings near the horizon.
float auroraCurtain(float2 p, float t, float footprint) {
    float2 w = float2(noise2(p * 0.45 + float2(t, 0.0)), noise2(p * 0.45 + float2(5.2, 1.3 - t)));
    p += (w - 0.5) * 3.2;
    // Patches, not a full sky; more of them far out over the horizon than straight overhead.
    float activity = smoothstep(0.4 - 0.12 * saturate(length(p) / 25.0), 0.75, noise2(p * 0.12 + float2(3.7, t * 0.5)));
    float k = 26.0 / (1.0 + footprint * 12.0);
    // The fine octave is the first to alias: it fades out first.
    float fine = saturate(1.0 - footprint * 3.0);
    float n = noise2(p * 0.7) * lerp(1.0, 0.7, fine) + (noise2(p * 1.6 + 9.1) - 0.5) * 0.3 * fine + 0.15 * fine;
    return exp(-abs(n - 0.5) * k) * pow(k / 26.0, 0.6) * activity;
}

// The glowing curtains, marched through `slices` layers of height (40 = full quality).
// Fewer slices take bigger steps through the same height range. jitter: 0..1 start offset,
// changing every frame so TAA smooths the banding of the low slice counts.
float3 auroraCurtains(float3 rd, float slices, float jitter, float pixAngle) {
    if (rd.y <= 0.0) return 0;
    float ca = cos(u_Sky.z), sa = sin(u_Sky.z);
    float2 flat = float2(rd.x * ca - rd.z * sa, rd.x * sa + rd.z * ca);
    float t = u_Proj2.z * 0.02 * u_Sky3.x;
    float stride = 40.0 / slices;
    float3 acc = 0, avg = 0;
    [loop] for (int i = 0; i < (int)slices; i++) {
        float fi = (i + jitter) * stride;
        float height = 1.0 + pow(fi, 1.4) * 0.012;
        float den = rd.y * 1.6 + 0.12;
        float q = height / den * 1.6;
        float2 p = flat * q;
        // How far p moves per pixel: along the slice (q) and towards the horizon (dq/dy).
        float footprint = (q + 1.6 * q / den) * pixAngle;
        float curtain = auroraCurtain(p, t, footprint);
        float3 tint = lerp(float3(0.12, 1.0, 0.4), float3(0.15, 0.65, 0.95), saturate((fi - 8.0) / 24.0));
        tint = lerp(tint, float3(0.75, 0.25, 0.9), saturate((fi - 22.0) / 18.0));
        avg = lerp(avg, tint * curtain, 1.0 - pow(0.55, stride));
        acc += avg * exp2(-fi * 0.085) * smoothstep(0.0, 4.0, fi) * stride;
    }
    return acc * 0.2 * smoothstep(0.0, 0.06, rd.y);
}

// The clear sky without its clouds and stars: the gradient from the horizon to the zenith and the sun with
// its glow, coloured as for a sun at height elev (sin). warm: SkyColorElevation is set (Golden Hour): the
// sun and its glow take the low sun's orange too.
float3 clearSkyBase(float3 rd, float3 sun, float elev, bool warm) {
    float y = max(rd.y, 0.0);
    float day = saturate(elev * 4.0 + 0.3);
    float3 zenith = lerp(float3(0.02, 0.03, 0.08), float3(0.12, 0.3, 0.75), day);
    float3 horizon = lerp(float3(0.9, 0.45, 0.25), float3(0.6, 0.78, 1.0), saturate(elev * 3.0));
    float rise = 0.45;
    if (warm) {
        // Orange, not salmon (my ESWC test 2026-12-08, screen 448): the plain mix of the low sun's orange and the
        // day's pale blue is pink at the horizon and mauve above it. A deeper orange that gives way to the blue
        // later (squared), a slightly warmer zenith, and the horizon's colour reaching higher up. Still peach in my
        // screen 450: a tick more yellow in the horizon (green up, blue down) and less blue and red above, where
        // the two mixed to mauve (previewer 450: upper sky R/B 1.08 -> 1.13, G/B 0.99 -> 1.05).
        // That went yellow (my screens 455/456): the green back down, the lower blue kept (horizon hue about 25 degrees).
        float t = saturate(elev * 3.0);
        horizon = lerp(float3(1.0, 0.53, 0.2), float3(0.6, 0.78, 1.0), t * t);
        zenith *= float3(1.15, 1.0, 0.78);
        rise = 0.65;
    }
    horizon *= lerp(0.15, 1.0, day);
    float3 col = lerp(horizon, zenith, pow(y, rise));
    float mu = dot(rd, sun);
    float3 sunCol = u_SunColor.rgb * (warm ? lerp(float3(1.0, 0.62, 0.38), 1.0, saturate(elev * 3.0)) : 1.0);
    // The glow around the sun follows Sun glow (1 = as it always was; only Golden Hour picks this sky).
    col += sunCol * (henyeyGreenstein(mu, 0.75) * 0.25 + pow(saturate(mu), 8.0) * 0.4) * day * u_Rays.z;
    // The sun as the game draws it: a soft bright core that blooms into a wide glow, no disc
    // with an edge (my vanilla screen, 2026-10-17). pow(mu, n) ~ exp(-n a^2 / 2): the core
    // falls to half at about 1.7 degrees, the glow at about 4.3; bright enough to bloom.
    float sunMu = saturate(mu);
    col += sunCol * (pow(sunMu, 1500.0) * 16.0 + pow(sunMu, 250.0) * 2.5 * u_Rays.z) * day;
    return col;
}

// SkyColorElevation (Golden Hour, 2.1.1): our sky's colours as for a lower sun than the one that lights the
// scene (the sun stands where it stands). Not in the environment (the reflections) and not in the haze's and
// the ambient light's colour (PS_SkyAverage takes the difference back out): only the sky you see.
bool skyColourShifted() { return u_SkyLook.x > 1.5; }

// Procedural daytime atmosphere with drifting clouds (sky mode 1).
float3 clearSky(float3 rd) {
    float3 sun = u_SunWorld.xyz;
    bool shifted = skyColourShifted() && !g_skyEnv;
    float elev = shifted ? u_SkyLook.x - 2.0 : sun.y;
    float day = saturate(elev * 4.0 + 0.3);
    float3 col = clearSkyBase(rd, sun, elev, shifted);
    // Clouds on a plane.
    if (rd.y > 0.01) {
        float2 cp = rd.xz / rd.y * 2.0 + float2(u_Proj2.z * 0.01, u_Proj2.z * 0.004);
        float d = fbm(float3(cp, 0.0));
        float cover = smoothstep(0.62 - u_Sky2.x * 0.3, 0.85, d);
        float light = saturate(0.6 + 0.6 * dot(normalize(float3(rd.x, 0.0, rd.z) + 1e-4), normalize(float3(sun.x, 0.0, sun.z) + 1e-4)));
        float3 cloudCol = lerp(float3(0.55, 0.6, 0.7) * lerp(0.2, 1.0, day), u_SunColor.rgb * 1.2, light * day);
        col = lerp(col, cloudCol, cover * smoothstep(0.01, 0.15, rd.y) * 0.9);
    }
    // Night: fade to a starry sky.
    col += spaceBackground(rd, true) * saturate(1.0 - day * 1.5) * 0.6;
    return col;
}

// FSR 1 EASU (AMD FidelityFX Super Resolution, edge-adaptive spatial upsampling), for the
// effects rendered at half resolution and for RenderScale (PS_FsrEasu). 12 taps around the
// sample, an edge direction and length from the luma gradients, then a Lanczos-like kernel
// stretched along the edge, clamped to the 4 nearest texels so it never rings. size = input
// w, h, 1/w, 1/h. Ported from AMD's ffx_fsr1.h (EASU here, RCAS at PS_FsrRcas):
//
//   Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.
//
//   Permission is hereby granted, free of charge, to any person obtaining a copy of this
//   software and associated documentation files (the "Software"), to deal in the Software
//   without restriction, including without limitation the rights to use, copy, modify, merge,
//   publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons
//   to whom the Software is furnished to do so, subject to the following conditions:
//
//   The above copyright notice and this permission notice shall be included in all copies or
//   substantial portions of the Software.
//
//   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
//   INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
//   PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE
//   FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
//   OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
//   DEALINGS IN THE SOFTWARE.
void easuSet(inout float2 dir, inout float len, float w, float lA, float lB, float lC, float lD, float lE) {
    float dc = lD - lC, cb = lC - lB;
    float lenX = max(abs(dc), abs(cb));
    lenX = lenX > 0.0 ? 1.0 / lenX : 0.0;
    float dirX = lD - lB;
    dir.x += dirX * w;
    lenX = saturate(abs(dirX) * lenX);
    len += lenX * lenX * w;
    float ec = lE - lC, ca = lC - lA;
    float lenY = max(abs(ec), abs(ca));
    lenY = lenY > 0.0 ? 1.0 / lenY : 0.0;
    float dirY = lE - lA;
    dir.y += dirY * w;
    lenY = saturate(abs(dirY) * lenY);
    len += lenY * lenY * w;
}

void easuTap(inout float3 aC, inout float aW, float2 off, float2 dir, float2 len2, float lob, float clp, float3 c) {
    float2 v = float2(off.x * dir.x + off.y * dir.y, off.x * -dir.y + off.y * dir.x) * len2;
    float d2 = min(dot(v, v), clp);
    float wB = 0.4 * d2 - 1.0, wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = 1.5625 * wB - 0.5625;
    float w = wB * wA;
    aC += c * w;
    aW += w;
}

float easuLuma(float3 c) { return c.g + 0.5 * (c.r + c.b); }

float3 easuSample(sampler2D tex, float2 uv, float4 size) {
    float2 pp = uv * size.xy - 0.5;
    float2 fp = floor(pp);
    float2 f = pp - fp;
    float2 base = (fp + 0.5) * size.zw;
    #define EASU_TAP(x, y) tex2Dlod(tex, float4(base + float2(x, y) * size.zw, 0, 0)).rgb
    float3 b = EASU_TAP(0, -1), c = EASU_TAP(1, -1);
    float3 e = EASU_TAP(-1, 0), F = EASU_TAP(0, 0), g = EASU_TAP(1, 0), h = EASU_TAP(2, 0);
    float3 i = EASU_TAP(-1, 1), j = EASU_TAP(0, 1), k = EASU_TAP(1, 1), l = EASU_TAP(2, 1);
    float3 n = EASU_TAP(0, 2), o = EASU_TAP(1, 2);
    #undef EASU_TAP
    float bL = easuLuma(b), cL = easuLuma(c), eL = easuLuma(e), fL = easuLuma(F), gL = easuLuma(g), hL = easuLuma(h);
    float iL = easuLuma(i), jL = easuLuma(j), kL = easuLuma(k), lL = easuLuma(l), nL = easuLuma(n), oL = easuLuma(o);
    float2 dir = 0;
    float len = 0;
    easuSet(dir, len, (1.0 - f.x) * (1.0 - f.y), bL, eL, fL, gL, jL);
    easuSet(dir, len, f.x * (1.0 - f.y), cL, fL, gL, hL, kL);
    easuSet(dir, len, (1.0 - f.x) * f.y, fL, iL, jL, kL, nL);
    easuSet(dir, len, f.x * f.y, gL, jL, kL, lL, oL);
    float dirR = dot(dir, dir);
    bool zero = dirR < 1.0 / 32768.0;
    dir = zero ? float2(1, 0) : dir * rsqrt(dirR);
    len = len * 0.5;
    len *= len;
    float stretch = dot(dir, dir) / max(abs(dir.x), abs(dir.y));
    float2 len2 = float2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    float lob = 0.5 + (0.21 - 0.5) * len;
    float clp = 1.0 / lob;
    float3 aC = 0;
    float aW = 0;
    easuTap(aC, aW, float2(0, -1) - f, dir, len2, lob, clp, b);
    easuTap(aC, aW, float2(1, -1) - f, dir, len2, lob, clp, c);
    easuTap(aC, aW, float2(-1, 1) - f, dir, len2, lob, clp, i);
    easuTap(aC, aW, float2(0, 1) - f, dir, len2, lob, clp, j);
    easuTap(aC, aW, float2(0, 0) - f, dir, len2, lob, clp, F);
    easuTap(aC, aW, float2(-1, 0) - f, dir, len2, lob, clp, e);
    easuTap(aC, aW, float2(1, 1) - f, dir, len2, lob, clp, k);
    easuTap(aC, aW, float2(2, 1) - f, dir, len2, lob, clp, l);
    easuTap(aC, aW, float2(2, 0) - f, dir, len2, lob, clp, h);
    easuTap(aC, aW, float2(1, 0) - f, dir, len2, lob, clp, g);
    easuTap(aC, aW, float2(1, 2) - f, dir, len2, lob, clp, o);
    easuTap(aC, aW, float2(0, 2) - f, dir, len2, lob, clp, n);
    float3 lo = min(min(F, g), min(j, k)), hi = max(max(F, g), max(j, k));
    return clamp(aC / max(aW, 1e-5), lo, hi);
}

// One sky mode. `mode` is a literal in every entry point, so each one only carries its own
// sky (smaller shaders, faster to compile and to run). The aurora's curtains come from the
// half-res pass in s1 (u_Pass0 = its size).
// Under our night skies: streaks of cloud low over the horizon and the last of the dusk along it,
// as the game's own night sky has them (my screen 245 against 246: our night was a clean black with
// sharp stars and a grey band, "too clean"). The clouds hide the stars behind them, faintly lit by
// the band below; the band is warm toward the west (the sun's side), blue elsewhere.
// The dusk band's colour along the horizon in direction rd (warm toward the west).
float3 nightDusk(float3 rd) {
    float3 west = normalize(rotateY(float3(-0.8, 0.0, 0.6), u_Sky.z));
    float side = saturate(dot(normalize(float3(rd.x, 0.0, rd.z) + 1e-5), west) * 0.5 + 0.5);
    return lerp(float3(0.016, 0.026, 0.055), float3(0.070, 0.042, 0.026), side * side * side);
}

float3 nightClouds(float3 c, float3 rd) {
    float y = rd.y;
    float band = exp(-max(y, 0.0) * 6.0);
    float3 dusk = nightDusk(rd);
    c += dusk * band * saturate(u_Sky.y * 1.5);
    if (y > 0.0) {
        // Long thin streaks along the horizon from any direction: coarse around (the horizontal
        // direction on a circle, no seam), fine up and down (1 / height, as layers far away).
        float2 h = normalize(rd.xz + 1e-5);
        float d = fbm(float3(h.x * 2.2, 0.55 / (y + 0.05) + u_Proj2.z * 0.002, h.y * 2.2) + float3(3.1, 0.0, 7.7));
        float cover = smoothstep(0.38, 0.62, d) * smoothstep(0.0, 0.03, y) * (1.0 - smoothstep(0.3, 0.7, y));
        // Dark streaks against the glow, their undersides lit by it.
        float3 cloud = lerp(float3(0.002, 0.003, 0.006), dusk * 1.4, band * smoothstep(0.6, 0.4, d));
        c = lerp(c, cloud, cover * 0.95 * saturate(u_Sky.y * 1.5));
    }
    return c;
}

float3 customSky(float3 rd, uniform int mode) {
    float3 c;
    if (mode == 1) {
        c = clearSky(rd);
    } else if (mode == 2) {
        c = spaceBackground(rd, true);
        float3 moon = normalize(rotateY(float3(0.4, 0.5, -0.75), u_Sky.z));
        float m = dot(rd, moon);
        c += float3(0.9, 0.95, 1.0) * (smoothstep(0.9993, 0.9996, m) * 3.0 + pow(saturate(m), 400.0) * 0.4);
        float4 planet = ringedPlanet(rd, moon, normalize(rotateY(float3(-0.62, 0.14, 0.8), u_Sky.z)));
        c = c * (1.0 - planet.a) + planet.rgb * 0.5;
        c += meteors(rd, saturate(u_Sky2.y));
        c = nightClouds(c, rd);
    } else if (mode == 3) {
        c = blackHoleSky(rd, blackHoleDirection(), u_BlackHole.w > 0.0 ? 70.0 / u_BlackHole.w : 0.0, true);
        float3 pdir = dirFromAngles(u_Planet.z, u_Planet.w);
        float4 planet = ringedPlanet(rd, normalize(blackHoleDirection() * 0.45 - pdir * 0.75 + float3(0, 0.35, 0)), pdir);
        c = c * (1.0 - planet.a) + planet.rgb;
        c += meteors(rd, saturate(u_Sky2.y));
    } else if (mode == 5) {
        c = ringWorldSky(rd);
        c += meteors(rd, saturate(u_Sky2.y) * 0.6);
    } else {
        c = spaceBackground(rd, true) * 0.7;
        c += meteors(rd, saturate(u_Sky2.y));
        // Below the horizon: dark ground haze (the space skies go on: you're in space).
        c = lerp(c, c * 0.15 + float3(0.01, 0.012, 0.02), smoothstep(0.0, -0.08, rd.y));
    }
    return c * u_Sky.w;
}

// How much of a sky pixel (by depth) is the game's sky and not foliage drawn over it (2.0). Leaves
// and branches are drawn blended without writing depth (TMO's Rally trees, my capture 166), so by
// depth alone the custom sky replaced the tree crowns. The game's sky is smooth from pixel to pixel
// (a photo or a gradient); leaves are a busy texture: where the game's colour changes a lot within
// a few pixels, its own picture stays. On a day sky only: a night map's sky has its stars (sharp),
// and near the sun the game's sun disc has an edge.
// Busy alone also took the edges of the game's painted clouds (a dark cloud against a bright
// sunset sky): under a night sky they stayed as thin dark smoke trails over the stars, the cloud
// bodies (smooth) went (B02 at night, my capture 176). The painted sky is a magnified texture: its
// edges are ramps, straight from pixel to pixel; leaves and twigs are sharp, the colour jumps back
// and forth. So foliage also needs a bend across the centre (second difference, any of the four
// lines through it), measured on the same nine taps. The stands' glass roofs (also drawn over the
// sky without depth) are smooth between their beams: there the mod's sky shows through them again,
// as before the busy test. Keeping them by nearby geometry kept cloud bits along every cable too.
// The edge pixels that passed both were still half the game's sky: a dark cloud's outline against
// a sunset is a mix of the two, and under a night sky it stayed as a thin grey rim around every
// cloud (Horror's real night on a sunset map, my screen 183). The thing in front is the dark end of
// the nine taps, the sky behind it the bright end: a pixel keeps the game's picture by its share of
// the dark end only (alpha), and that picture is taken down to the dark end's brightness (y) - the
// cloud's or the leaf's own colour, without the sky mixed in. Sky seen between leaves is replaced
// too now.
// x = how much of the pixel is sky (the mod's sky over it), y = the game's colour scaled to the
// thing in front.
float2 skyCoverage(float2 uv, float3 rd) {
    if (u_Light2.y < -0.5) return float2(1.0, 1.0);
    float2 px = u_Screen.zw * 2.0;
    float lo = 1e3, hi = 0.0;
    float l[9], w[9];
    [unroll] for (int j = -1; j <= 1; j++) {
        [unroll] for (int i = -1; i <= 1; i++) {
            float2 q = uv + float2(i, j) * px;
            int k = (j + 1) * 3 + (i + 1);
            l[k] = luma(toLinear(tex2Dlod(s2, float4(q, 0, 0)).rgb));
            // Only the sky's own neighbours: an edge against a wall or a tower is no foliage (it
            // kept the game's sky as a bright outline around everything).
            w[k] = tex2Dlod(s0, float4(q, 0, 0)).w >= SKY_Z ? 1.0 : 0.0;
            lo = w[k] > 0.5 ? min(lo, l[k]) : lo;
            hi = w[k] > 0.5 ? max(hi, l[k]) : hi;
        }
    }
    float busy = (hi - lo) / (hi + 0.05); // (no neighbour: hi 0, lo 1e3: negative, all sky)
    float bend = 0.0;
    [unroll] for (int m = 0; m < 4; m++) bend = max(bend, abs(l[m] + l[8 - m] - 2.0 * l[4]) * w[m] * w[8 - m]);
    float keep = smoothstep(0.08, 0.2, busy) * smoothstep(0.25, 0.55, bend / (hi + 0.05));
    if (u_SunView.w > 0.5) keep *= smoothstep(0.995, 0.98, dot(rd, u_SunWorld.xyz));
    float alpha = saturate((hi - l[4]) / max(hi - lo, 1e-4));
    return float2(1.0 - keep * alpha, saturate(lo / max(l[4], 1e-4)));
}

// The sky environment (u_Pass1.x = 1): the same sky over the whole upper half of the sky, not only
// what is on screen, for the reflections (the lighting pass, s7). A stereographic map: the zenith
// in the middle, the horizon on the circle that touches the edges. Its alpha is 0 (an unbound
// sampler reads 1 there).
float2 skyEnvUV(float3 r) { return r.xz / (1.0 + abs(r.y)) * 0.5 + 0.5; }

// The sky's edge with MSAA (my captures 425 and 430: the floodlight masts' cables, the flagpoles and flags):
// the game's colour of a pixel at the edge of the sky holds the object and the game's sky behind it by their
// share of the samples, the readable depth only one of them. The pass put its sky over every pixel whose depth
// was the sky and none over the others: the object's share of a sky pixel went, and an object pixel kept the
// game's sky in it (a night map's sky is far darker than ours: a dark fringe, on and off from row to row as
// the depth said object or sky: stairs, "abgehackt"). Here, on either side of the edge: the game's sky G (the
// sky pixels two out, else one out), the object's colour O (the object pixels two out, else one out: the least
// mixed), the object's share a of this pixel's colour C along O - G. xyz = G, w = a; w < 0: no edge here (no
// object or no sky around, or the object not told apart from the game's sky).
// The k-th of the 16 taps (0..7 the neighbours, 8..15 the same two pixels out), in pixels.
float2 skyEdgeTap(float k) {
    float n = fmod(k, 8.0);
    float dy = n < 2.5 ? -1.0 : (n < 4.5 ? 0.0 : 1.0);
    float dx = n < 2.5 ? n - 1.0 : (n < 4.5 ? (n < 3.5 ? -1.0 : 1.0) : n - 6.0);
    return float2(dx, dy) * (k < 7.5 ? 1.0 : 2.0);
}

float4 skyEdge(float2 uv) {
    float2 px = u_Screen.zw;
    float3 sky1 = 0, sky2 = 0, obj1 = 0, obj2 = 0;
    float n1 = 0, n2 = 0, m1 = 0, m2 = 0;
    // Depth only first: most pixels have no edge near them (every object pixel of the screen comes here).
    float skyTaps = 0;
    [loop] for (int t = 0; t < 16; t++) skyTaps += tex2Dlod(s0, float4(uv + skyEdgeTap(t) * px, 0, 0)).w >= SKY_Z ? 1.0 : 0.0;
    if (skyTaps < 0.5 || skyTaps > 15.5) return float4(0, 0, 0, -1);
    // A loop, not unrolled: fxc hoisted every fetch and ran out of temp registers (X4505).
    [loop] for (int k = 0; k < 16; k++) {
        float2 q = uv + skyEdgeTap(k) * px;
        float sky = tex2Dlod(s0, float4(q, 0, 0)).w >= SKY_Z ? 1.0 : 0.0;
        float3 c = toLinear(tex2Dlod(s2, float4(q, 0, 0)).rgb);
        if (k < 8) { sky1 += c * sky; n1 += sky; obj1 += c * (1.0 - sky); m1 += 1.0 - sky; }
        else { sky2 += c * sky; n2 += sky; obj2 += c * (1.0 - sky); m2 += 1.0 - sky; }
    }
    if (m1 + m2 < 0.5 || n1 + n2 < 0.5) return float4(0, 0, 0, -1);
    float3 g = n2 > 0.5 ? sky2 / n2 : sky1 / n1;
    float3 o = m2 > 0.5 ? obj2 / m2 : obj1 / m1;
    float3 d = o - g;
    float dd = dot(d, d);
    if (dd < 1e-3) return float4(0, 0, 0, -1);
    float3 c = toLinear(tex2Dlod(s2, float4(uv, 0, 0)).rgb);
    float a = saturate(dot(c - g, d) / dd);
    // An object pixel: its colour tells its share only on an even object (a pole, a cable). On a patterned one
    // (a flag's letters and stripes) a darker texel read as more sky: light specks and outlines (my previewer
    // test of capture 430). There the share fades to 1 (the game's pixel kept) as the object's colours leave
    // the line from the game's sky to the object's colour (a mix of the two stays on it, a pattern does not).
    if (tex2Dlod(s0, float4(uv, 0, 0)).w < SKY_Z) {
        float off = 0;
        [loop] for (int m = 0; m < 16; m++) {
            float2 q = uv + skyEdgeTap(m) * px;
            float3 e = toLinear(tex2Dlod(s2, float4(q, 0, 0)).rgb) - g;
            float3 across = e - d * (dot(e, d) / dd);
            off = max(off, dot(across, across) * (tex2Dlod(s0, float4(q, 0, 0)).w < SKY_Z ? 1.0 : 0.0));
        }
        float3 across = c - g - d * (dot(c - g, d) / dd);
        off = max(off, dot(across, across));
        a = lerp(a, 1.0, smoothstep(0.03, 0.12, off / dd));
    }
    return float4(g, a);
}

// Pass: custom sky (full res, only where depth = sky). s0 = full normal/depth, s2 = the game's
// colour (the coverage test). alpha = how much of the pixel is sky. u_Pass1.x = 1: the environment.
float4 skyPass(float2 uv, uniform int mode) {
    // Not the ring world (5): it is at the slot limit (the pipeline makes no environment for it).
    bool env = mode != 5 && u_Pass1.x > 0.5;
    float2 q = uv * 2.0 - 1.0;
    q /= max(length(q), 1.0); // outside the circle: the horizon (bilinear taps at its edge)
    float q2 = dot(q, q);
    float3 rd = float3(2.0 * q.x, 1.0 - q2, 2.0 * q.y) / (1.0 + q2);
    // Not the ring world (5): at its slot limit. The aurora's edge pixels go without its curtains.
    float4 edge = float4(0, 0, 0, -1);
    bool objectEdge = false;
    if (!env) {
        if (tex2Dlod(s0, float4(uv, 0, 0)).w < SKY_Z) {
            // An object pixel at the sky's edge: the lighting pass lights it as an object, keeps the object's
            // share of it and adds ours for the rest (alpha below -1 marks it; every other object pixel gets 0).
            if (mode == 5) return 0;
            edge = skyEdge(uv);
            if (edge.w < 0.0) return 0;
            objectEdge = true;
        } else if (mode != 5) {
            edge = skyEdge(uv);
        }
        rd = viewToWorldDir(normalize(viewPosition(uv, 1.0)));
    }
    g_skyEnv = env;
    float3 c = customSky(rd, mode); // once: the skies are long (PS_SkyRing near the slot limit)
    if (env) return float4(min(c, 12.0), 0);
    if (mode != 5 && edge.w >= 0.0) {
        float3 here = toLinear(tex2Dlod(s2, float4(uv, 0, 0)).rgb);
        float3 ours = (1.0 - edge.w) * min(c, 12.0);
        // Object pixel: ours for the sky's share, and the part of the game's colour that was the object (k, by
        // brightness) for the lighting pass to keep of its lit colour. Continuous: a = 1 keeps it as it was.
        float k = saturate(luma(max(here - (1.0 - edge.w) * edge.xyz, 0.0)) / max(luma(here), 1e-4));
        if (objectEdge) return float4(ours, -1.0 - k);
        // Sky pixel: the object's share kept, this pixel's colour less the game's sky behind it, plus ours.
        return float4(max(here - (1.0 - edge.w) * edge.xyz, 0.0) + ours, 1.0 - edge.w);
    }
    if (mode == 4) c += easuSample(s1, uv, u_Pass0) * u_Sky.w * u_Sky2.z; // the aurora's strength: SkyEffectSize (1 = as up to 1.7)
    // The game's own picture where foliage covers its sky (blended here: the lighting pass has no
    // instruction slots left for it).
    float2 coverage = skyCoverage(uv, rd);
    float cover = coverage.x;
    // The foliage kept gets the night as the ground does (the lighting pass: bluer, darker).
    float3 game = toLinear(tex2Dlod(s2, float4(uv, 0, 0)).rgb) * coverage.y;
    game = lerp(game, luma(game) * float3(0.55, 0.72, 1.0), u_Sky.y * 0.55) * lerp(1.0, 0.16, u_Sky.y);
    return float4(lerp(game, min(c, 12.0), cover), cover);
}
float4 PS_SkyClear(float2 uv : TEXCOORD0) : COLOR0 { return skyPass(uv, 1); }
float4 PS_SkyStars(float2 uv : TEXCOORD0) : COLOR0 { return skyPass(uv, 2); }
float4 PS_SkyBlackHole(float2 uv : TEXCOORD0) : COLOR0 { return skyPass(uv, 3); }
float4 PS_SkyAurora(float2 uv : TEXCOORD0) : COLOR0 { return skyPass(uv, 4); }
float4 PS_SkyRing(float2 uv : TEXCOORD0) : COLOR0 { return skyPass(uv, 5); }

// Pass: the aurora's curtains at half resolution. Only where one of the four full-res
// pixels below is sky. s0 = full normal/depth, u_Pass0.x = slices, u_Pass0.zw = full texel
float4 PS_AuroraHalf(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float2 o = u_Pass0.zw * 0.5;
    float z = max(max(tex2Dlod(s0, float4(uv + float2(-o.x, -o.y), 0, 0)).w, tex2Dlod(s0, float4(uv + float2(o.x, -o.y), 0, 0)).w),
                  max(tex2Dlod(s0, float4(uv + float2(-o.x, o.y), 0, 0)).w, tex2Dlod(s0, float4(uv + float2(o.x, o.y), 0, 0)).w));
    if (z < SKY_Z) return 0;
    float3 rd = viewToWorldDir(normalize(viewPosition(uv, 1.0)));
    float3 rdNext = viewToWorldDir(normalize(viewPosition(uv + float2(0.0, u_Pass0.w * 2.0), 1.0)));
    return float4(auroraCurtains(rd, u_Pass0.x, ign(vpos), length(rdNext - rd)), 1);
}

// Lightning bolt (u_Light2.w = azimuth + 7 * distance step 0..50, < 0 = none): a jagged
// channel from the cloud base down to the ground, with two branches. Drawn in angular
// space around the strike's direction; geometry hides its lower part like a real one.
float boltWalk(float x, float seed) { // piecewise-linear random walk: the zigzag of a channel
    float i = floor(x);
    float a = hash12(float2(i, seed)) * 2.0 - 1.0;
    float b = hash12(float2(i + 1.0, seed)) * 2.0 - 1.0;
    return lerp(a, b, frac(x));
}

float boltPath(float h, float seed) {
    return boltWalk(h * 6.0, seed) * 0.55 + boltWalk(h * 21.0, seed + 3.1) * 0.2 + boltWalk(h * 67.0, seed + 7.7) * 0.06;
}

float boltLine(float d, float width) {
    return exp(-d * d / (width * width)) + 0.015 * exp(-abs(d) / (width * 6.0));
}

float3 lightningBolt(float3 rd) {
    if (u_Light2.w < 0.0 || u_Light2.z <= 0.02) return 0;
    float stepD = floor(u_Light2.w / 7.0);
    float az = u_Light2.w - stepD * 7.0;
    float distance = stepD / 50.0;
    float range = lerp(900.0, 4500.0, distance);
    // Storm clouds tower high: the channel starts well above the visible cloud base.
    float base = max(u_Clouds.x > 0.0 ? u_Clouds.z : 650.0, 900.0) - u_UpView.w;
    float top = atan(max(base, 100.0) / range); // elevation where the channel leaves the cloud
    float da = atan2(rd.x, rd.z) - az;
    da -= 6.2831853 * floor(da / 6.2831853 + 0.5);
    float e = asin(clamp(rd.y, -1.0, 1.0));
    float h = e / top; // 0 = ground .. 1 = cloud base
    float2 q = float2(da * cos(e), e) / top;
    if (h < -0.1 || h > 1.1 || abs(q.x) > 1.2) return 0;
    // About 4 m of glowing channel, never thinner than a pixel.
    float px = 2.0 / (u_Proj.y * u_Screen.y);
    float width = max(4.0 / range, px * 0.8) / top;
    float seed = az * 13.7;
    float mainX = boltPath(h, seed) * 0.35;
    float b = boltLine(q.x - mainX, width);
    // Branches: split off the main channel and wander sideways, fading out.
    [loop] for (int k = 0; k < 2; k++) {
        float h0 = k == 0 ? 0.78 : 0.5;
        float len = k == 0 ? 0.35 : 0.25;
        float t = (h0 - h) / len; // 0 at the fork .. 1 at the tip
        if (t < 0.0 || t > 1.0) continue;
        float side = hash12(float2(seed, k)) > 0.5 ? 1.0 : -1.0;
        float x = boltPath(h0, seed) * 0.35 + side * t * len * 0.8 + boltWalk(t * 9.0, seed + k * 5.3) * 0.05 * t;
        b += boltLine(q.x - x, width * 0.7) * 0.5 * (1.0 - t);
    }
    // The channel fades into the cloud base and is dimmer and hazier far away.
    b *= smoothstep(1.08, 0.92, h) * (1.0 - 0.55 * distance);
    float strobe = saturate(u_Light2.z * 1.4 - 0.15);
    return float3(0.82, 0.86, 1.0) * b * strobe * 10.0;
}


// ---------------------------------------------------------------------------------
// Pass 3: average sky colour near the horizon (1x1), used as fog colour.
//   s0 = scene colour, s1 = full normal/depth, s2 = custom sky (when enabled),
//   s3 = last frame's average, s6 = last frame's realistic clouds, u_Pass0.x = blend towards this frame, u_Pass0.y = 1: no history
// ---------------------------------------------------------------------------------
float4 PS_SkyAverage(float2 uv : TEXCOORD0) : COLOR0 {
    float3 sum = 0;
    float wsum = 0;
    [loop] for (int y = 0; y < 10; y++) {
        [loop] for (int x = 0; x < 16; x++) {
            float2 suv = float2((x + 0.5) / 16.0, (y + 0.5) / 10.0 * 0.75);
            float z = tex2Dlod(s1, float4(suv, 0, 0)).w;
            if (z >= SKY_Z) {
                float3 rd = viewToWorldDir(normalize(viewPosition(suv, 1.0)));
                float w = exp(-max(rd.y, 0.0) * 6.0); // favour the horizon
                float3 skyCol = u_Sky.x > 0.5 ? tex2Dlod(s2, float4(suv, 0, 0)).rgb : toLinear(tex2Dlod(s0, float4(suv, 0, 0)).rgb);
                // SkyColorElevation: the haze and the ambient light keep the colour of the sky as the sun lights it.
                [branch] if (u_Sky.x > 0.5 && u_Sky.x < 1.5 && skyColourShifted()) {
                    float3 sun = u_SunWorld.xyz;
                    skyCol = max(skyCol + (clearSkyBase(rd, sun, sun.y, false) - clearSkyBase(rd, sun, u_SkyLook.x - 2.0, true)) * u_Sky.w, 0.0);
                }
                if (u_RealClouds.x > 0.5) {
                    float4 cloud = tex2Dlod(s6, float4(suv, 0, 0));
                    skyCol = skyCol * lerp(1.0, cloud.a, u_Clouds.x) + cloud.rgb * lerp(1.0, 0.45, u_Sky.y) * u_Clouds.x;
                }
                sum += skyCol * w;
                wsum += w;
            }
        }
    }
    // A few sky pixels (a gap in a roof) are no average of the sky: lean on the fallback until
    // enough are seen, instead of switching hard between them.
    float3 fallback = u_SkyColor.rgb * 0.6;
    float3 avg = lerp(fallback, sum / max(wsum, 1e-4), saturate(wsum / 2.0));
    float4 current = float4(avg, saturate(wsum / 20.0));
    if (u_Pass0.y > 0.5) return current;
    return lerp(tex2Dlod(s3, float4(0.5, 0.5, 0, 0)), current, u_Pass0.x);
}

// ---------------------------------------------------------------------------------
// Shelter (1x1): how much of the rain or snow is kept off the camera (a wide roof, a
// tunnel, a building), so the lens dries off there. Like the drops (pipeline.cpp,
// `sheltered`): the way the rain comes - back up against u_Pass1.xyz, its velocity, 40 m -
// is blocked by a roof's underside or a solid. Five rays around the camera: a pipe or a
// narrow bridge right above dries one of them, not the lens.
//   s0 = height map, s1 = last frame's shelter, s2 = undersides (ceiling map)
//   u_Pass0.x = blend, u_Pass0.y = 1: no history
// ---------------------------------------------------------------------------------
float rainBlocked(float3 w, float3 d) {
    float3 p = w;
    bool under = false;
    [loop] for (int i = 1; i <= 7; i++) {
        float t = i / 7.0;
        float3 q = w + d * (40.0 * t * t);
        float2 m = (q.xz - u_HeightMap.xy) / u_HeightMap.z;
        if (any(m < 0.0) || any(m > 1.0)) return 0.0;
        float top = tex2Dlod(s0, float4(m, 0, 0)).r - 10000.0;
        float roof = tex2Dlod(s2, float4(m, 0, 0)).r - 10000.0;
        under = roof > -9000.0 && q.y < roof;
        if (roof > -9000.0 && p.y < roof && q.y >= roof) return 1.0;
        if (!under && q.y < top - 0.3) return 1.0;
        p = q;
    }
    return under ? 1.0 : 0.0;
}

float4 PS_Shelter(float2 uv : TEXCOORD0) : COLOR0 {
    float3 cam = cameraWorld();
    float3 d = -normalize(u_Pass1.xyz);
    float blocked = 0.0;
    [loop] for (int i = 0; i < 5; i++) {
        float2 o = i == 0 ? float2(0, 0) : float2(i == 1 ? 3.0 : (i == 2 ? -3.0 : 0.0), i == 3 ? 3.0 : (i == 4 ? -3.0 : 0.0));
        blocked += rainBlocked(cam + float3(o.x, 0.0, o.y), d);
    }
    float4 current = float4(saturate((blocked - 1.0) / 3.0), 0, 0, 1);
    if (u_Pass0.y > 0.5) return current;
    return lerp(tex2Dlod(s1, float4(0.5, 0.5, 0, 0)), current, u_Pass0.x);
}

// ---------------------------------------------------------------------------------
// Volumetric clouds (half res): a ray-marched cumulus layer, lit by the sun or the moon.
// Rendered for every pixel as if it were sky; the lighting pass composites it over sky pixels.
// Over frames: each frame starts its march at another depth and the result is blended into the
// last frame's clouds, found where the cloud layer was seen then. The layer sits behind
// everything, so nothing hides it from one frame to the next and the history always fits.
//   s4 = sky average (1x1), s5 = last frame's clouds (bilinear), s7 = tiling cloud noise
//   (r: Perlin-Worley, g/b/a: Worley octaves)
//   u_Pass0.x = share of this frame (1 = no history), u_Pass0.y = frame (0..63)
//   out.rgb = in-scattered light, out.a = transmittance
// ---------------------------------------------------------------------------------
float cloudShape(float3 p, float heightFrac) {
    float3 wind = float3(u_Proj2.z * 32.0, u_Proj2.z * 4.0, u_Proj2.z * 12.0) * (0.4 + u_Nature.z * 4.0);
    float4 n = tex3Dlod(s7, float4((p + wind) / 5600.0, 0));
    float shape = n.r * 0.75 + n.g * 0.25;
    // Flat, dense bottoms and rounded, thinning tops.
    float profile = smoothstep(0.0, 0.1, heightFrac) * smoothstep(1.0, 0.5, heightFrac);
    float coverage = u_Clouds.y;
    // Half the old ramp: the edge of a cloud is a few dozen metres, not a few hundred (soft grey
    // cotton with no outline, my screen 181).
    return saturate((shape * profile - (1.0 - coverage * 0.9)) / max(coverage * 0.3, 0.05));
}

float cloudDensity(float3 p, float heightFrac, float d) {
    // Erode the edges with finer noise: billows on the sides, wisps underneath.
    float3 wind = float3(u_Proj2.z * 50.0, -u_Proj2.z * 9.0, u_Proj2.z * 19.0) * (0.4 + u_Nature.z * 4.0);
    float4 n = tex3Dlod(s7, float4((p + wind) / 620.0, 0));
    float detail = n.g * 0.5 + n.b * 0.3 + n.a * 0.2;
    detail = lerp(1.0 - detail, detail, saturate(heightFrac * 4.0)); // wispy below, billowy above
    float erode = detail * 0.6;
    return saturate((d - erode) / (1.0 - erode));
}

float4 PS_Clouds(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float3 rd = viewToWorldDir(normalize(viewPosition(uv, 1.0)));
    float base = u_Clouds.z, thickness = u_Clouds.w;
    float camY = u_UpView.w;
    if (rd.y < 0.012 || camY > base) return float4(0, 0, 0, 1);
    float t0 = (base - camY) / rd.y;
    float t1 = min((base + thickness - camY) / rd.y, t0 + thickness * 5.0);
    float steps = u_Quality.z;
    float dt = (t1 - t0) / steps;
    // Gradient noise turned by the golden ratio each frame: over the frames every pixel samples
    // the whole step, the history averages that out (no pattern left, also without TAA).
    float jitter = frac(52.9829189 * frac(dot(vpos, float2(0.06711056, 0.00583715))) + u_Pass0.y * 0.618034);
    float t = t0 + dt * jitter;
    float3 cam = cameraWorld();

    bool sunKnown = u_SunView.w > 0.5;
    float3 sun = sunKnown ? u_SunWorld.xyz : float3(0, 1, 0);
    float mu = dot(rd, sun);
    float day = sunKnown ? u_SunWorld.w : 0.2;
    // The sun's (or the moon's) colour at its strength: on a night map the game's "sun" is the
    // moon, daylight 0.35 at most (pipeline: gameNight).
    float3 sunLight = u_SunColor.rgb / max(luma(u_SunColor.rgb), 0.1) * 2.2 * day;
    // Night map (u_Light2.y -1): moonlight is weak and nearly white to the eye; the game's violet
    // "moon colour" made violet smoke of them.
    if (u_Light2.y < -0.5) sunLight = lerp(luma(u_SunColor.rgb).xxx, u_SunColor.rgb, 0.35) / max(luma(u_SunColor.rgb), 0.1) * 0.8 * day;
    float4 skyAvg = tex2Dlod(s4, float4(0.5, 0.5, 0, 0));
    // Light from the sky dome: the sky the scene has. The preset's sky colour only by day: at night
    // it lit the clouds as bright as a day sky would, flat grey smoke on a dark sky (screen 181).
    float3 ambient = skyAvg.rgb * (u_Light2.y < -0.5 ? 0.55 : 0.8) + u_SkyColor.rgb * 0.25 * day * day;
    // Two lobes: a bright silver lining towards the sun, a little back scattering.
    float phaseFwd = henyeyGreenstein(mu, 0.65) * 4.0 * PI;
    float phaseBack = henyeyGreenstein(mu, -0.15) * 4.0 * PI;

    float transmittance = 1.0;
    float3 scattered = 0;
    float depthSum = 0.0, depthWeight = 0.0;
    [loop] for (int i = 0; i < (int)steps; i++) {
        float3 pos = cam + rd * t;
        float hf = (pos.y - base) / thickness;
        float shape = cloudShape(pos, hf);
        [branch] if (shape > 0.0) {
            float d = cloudDensity(pos, hf, shape);
            if (d > 0.003) {
                // Optical depth towards the light (4 growing steps through the coarse shape).
                float od = 0.0;
                [unroll] for (int j = 1; j <= 4; j++) {
                    float3 lp = pos + sun * (j * j * 45.0);
                    od += cloudShape(lp, (lp.y - base) / thickness) * (j * 2 - 1) * 45.0;
                }
                // Beer's law in three octaves standing in for multiple scattering (Wrenninge):
                // the sunlit side bright, the core and the far side dark but never black.
                float direct = exp(-od * 0.016) * (phaseFwd * 0.7 + phaseBack * 0.3) +
                               exp(-od * 0.004) * 0.45 * lerp(phaseFwd, 1.0, 0.6) +
                               exp(-od * 0.001) * 0.18;
                // Powder: thin edges facing the light scatter less of it back (dark-edged billows
                // seen with the sun behind, bright rims seen against it).
                float powder = lerp(1.0 - exp(-d * 12.0), 1.0, saturate(mu * 0.5 + 0.5));
                // Sky light: from above, the bottoms see less of it.
                float skyLit = lerp(0.2, 1.0, saturate(hf * 1.4)) * lerp(1.0, 0.6, saturate(d));
                float3 light = sunLight * direct * powder + ambient * skyLit * 1.1;
                float stepT = exp(-0.05 * d * dt);
                float absorbed = transmittance * (1.0 - stepT);
                scattered += absorbed * light;
                depthSum += absorbed * t;
                depthWeight += absorbed;
                transmittance *= stepT;
                if (transmittance < 0.02) break;
            }
        }
        t += dt;
    }
    // Far clouds dissolve into the horizon haze.
    float fade = exp(-t0 / 22000.0) * smoothstep(0.012, 0.07, rd.y);
    float4 current = float4(scattered * fade, lerp(1.0, transmittance, fade));
    if (u_Pass0.x >= 1.0) return current;

    // Where the layer was seen last frame: at the depth the light came from (the base without
    // clouds). Wind moves it by metres a second at a kilometre or more: no smear to speak of.
    float hit = depthWeight > 1e-3 ? depthSum / depthWeight : t0;
    float prevZ;
    float2 prevUV = reproject(cam + rd * hit, prevZ);
    if (prevZ <= 0.0 || any(prevUV < 0.0) || any(prevUV > 1.0)) return current;
    float4 history = tex2Dlod(s5, float4(prevUV, 0, 0));
    return lerp(history, current, u_Pass0.x);
}

// ---------------------------------------------------------------------------------
// Realistic clouds (half res): what a look has in fair weather instead of PS_Clouds, in the
// same light and with the same history. Clouds of different sizes and heights, their edges eaten
// away in three finer steps, thin high streaks above them. The march goes in long steps through
// clear air and in short ones through a cloud: with one length for both the slices showed as
// terraces. The same march runs in OpenTMF (skyclouds.wgsl).
//   PS_CloudsReal: s4, s5, s7 as in PS_Clouds; u_Pass0.xy as there, u_Pass0.zw = texel of the
//   cloud image; u_Pass1.xy = which pixel of each u_Pass1.z x u_Pass1.z is marched, w = how far the
//   wind's time went since the last frame
//   out: COLOR0 as PS_Clouds, COLOR1.r = distance of the clouds / 16 m (FP16 ends at 65504)
// ---------------------------------------------------------------------------------
static const float CLOUD_SIGMA = 0.035; // extinction of the densest cloud (1/m)

struct CloudsOut {
    float4 color : COLOR0;
    float4 hit : COLOR1;
};

float4 cloudNoise(float3 q) { return tex3Dlod(s7, float4(q, 0)); }

// Weather over the whole sky: how much cloud there is around a place (x), how high it towers (y).
float2 realWeather(float3 q, float t) {
    float4 n = cloudNoise(float3(q.x + t * 12.8, 0.0, q.z + t * 4.8) / 19000.0 + float3(0.0, 0.37, 0.0));
    float m = smoothstep(0.35, 0.75, n.g * 0.6 + n.r * 0.4);
    return float2(u_Clouds.y * lerp(0.8, 1.22, m), lerp(0.35, 1.0, m));
}

float realShape(float3 q, float hf, float2 w, float t) {
    float3 o = q + float3(t * 12.8, t * 1.6, t * 4.8);
    float4 n = cloudNoise(o / 7200.0);
    float4 m = cloudNoise(o / 2700.0 + float3(0.3, 0.1, 0.7));
    float h = hf / w.y;
    float shape = n.r * 0.55 + n.g * 0.15 + m.r * 0.2 + m.g * 0.1;
    // A flat base, a rounded top.
    float profile = smoothstep(0.0, 0.07, h) * (1.0 - 0.5 * smoothstep(0.2, 1.0, h));
    return h > 0.0 && h < 1.0 ? saturate((shape * profile - (1.0 - w.x)) / 0.42) : 0.0;
}

float realDensity(float3 q, float hf, float d, float t) {
    float3 drift = float3(t * 20.0, t * -3.6, t * 7.6);
    float4 n = cloudNoise((q + drift) / 1100.0);
    float4 f = cloudNoise((q + drift * 1.3) / 270.0 + n.gba * 0.08);
    float billow = n.g * 0.55 + n.b * 0.3 + n.a * 0.15;
    float fine = f.g * 0.5 + f.b * 0.3 + f.a * 0.2;
    // Wisps at the base, billows above.
    float detail = 1.0 - (billow * 0.55 + fine * 0.45);
    float erode = lerp(1.0 - detail, detail, saturate(hf * 6.0)) * (1.0 - 0.35 * d);
    return saturate((d - erode) / (1.0 - erode) * 2.2);
}

// Thin high streaks above the cumulus.
float realCirrus(float3 rd, float3 cam, float t) {
    float2 q = cam.xz + rd.xz / max(rd.y, 0.05) * 7500.0 + float2(t * 9.0, t * 3.0);
    float2 v = float2(q.x * 0.85 + q.y * 0.53, q.y * 0.85 - q.x * 0.53);
    float4 a = cloudNoise(float3(v.x / 47000.0, 0.21, v.y / 26000.0));
    float4 b = cloudNoise(float3(v.x / 14000.0 + a.g * 0.35, 0.63, v.y / 6500.0 + a.r * 0.4));
    float4 c = cloudNoise(float3(v.x / 5200.0 + b.g * 0.3, 0.87, v.y / 2100.0 + b.r * 0.3));
    return smoothstep(0.48, 0.85, a.r * 0.45 + b.g * 0.35 + c.g * 0.2) * 0.55 * smoothstep(0.05, 0.3, rd.y);
}

// Last frame's clouds where the ray's cloud was then: seen from there, and u_Pass1.w of the wind's time
// earlier. False: it was not on the screen.
bool cloudHistory(float3 rd, float hit, out float4 kept) {
    float prevZ;
    float2 prevUV = reproject(cameraWorld() + rd * hit + float3(12.8, 1.6, 4.8) * u_Pass1.w, prevZ);
    kept = tex2Dlod(s5, float4(prevUV, 0, 0));
    return hit > 0.0 && prevZ > 0.0 && all(prevUV >= 0.0) && all(prevUV <= 1.0);
}

CloudsOut PS_CloudsReal(float2 vpos : VPOS) {
    CloudsOut o;
    float2 pixel = floor(vpos) * u_Pass1.z + u_Pass1.xy;
    float3 rd = viewToWorldDir(normalize(viewPosition((pixel + 0.5) * u_Pass0.zw, 1.0)));
    float base = u_Clouds.z, thickness = u_Clouds.w, wind = u_RealClouds.y;
    float3 cam = cameraWorld();
    o.color = float4(0, 0, 0, 1);
    o.hit = 0;
    if (rd.y < 0.012 || cam.y > base) return o;

    // The light on them, as in PS_Clouds.
    bool sunKnown = u_SunView.w > 0.5;
    float3 sun = sunKnown ? u_SunWorld.xyz : float3(0, 1, 0);
    float day = sunKnown ? u_SunWorld.w : 0.2;
    float sunLuma = luma(u_SunColor.rgb);
    float3 sunLight = u_SunColor.rgb / max(sunLuma, 0.1) * 2.2 * day;
    if (u_Light2.y < -0.5) sunLight = lerp(sunLuma.xxx, u_SunColor.rgb, 0.35) / max(sunLuma, 0.1) * 0.8 * day;
    float3 ambient = tex2Dlod(s4, float4(0.5, 0.5, 0, 0)).rgb * (u_Light2.y < -0.5 ? 0.55 : 0.8) + u_SkyColor.rgb * 0.25 * day * day;

    float t0 = (base - cam.y) / rd.y;
    float t1 = min((base + thickness - cam.y) / rd.y, t0 + thickness * 6.0);
    float longStep = (t1 - t0) / u_Quality.z;
    float shortStep = max(longStep * 0.2, 18.0);
    float jitter = frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))) + u_Pass0.y * 0.618034);
    float mu = dot(rd, sun);
    float gap = 1.0 - u_RealClouds.z * pow(saturate(mu), 40.0);
    float fwd = henyeyGreenstein(mu, 0.65) * 4.0 * PI;
    float back = henyeyGreenstein(mu, -0.15) * 4.0 * PI;

    float transmittance = 1.0;
    float3 scattered = 0;
    float depthSum = 0.0, depthWeight = 0.0;
    float t = t0 + longStep * jitter;
    float inside = 0.0; // above 0: in a cloud or just behind one
    [loop] for (int i = 0; i < 110; i++) {
        if (t >= t1) break;
        float3 pos = cam + rd * t;
        float hf = (pos.y - base) / thickness;
        float2 w = realWeather(pos, wind);
        w.x *= gap;
        float shape = realShape(pos, hf, w, wind);
        [branch] if (shape <= 0.0) {
            inside -= 1.0;
            t += inside > 0.0 ? shortStep : longStep;
        } else if (inside <= 0.0) {
            // Back to where the cloud may have begun.
            inside = 5.0;
            t = max(t - longStep + shortStep * jitter, t0);
        } else {
            inside = 5.0;
            // Longer steps the less one still sees of the cloud behind.
            float dt = shortStep * (1.0 + 1.5 * (1.0 - transmittance));
            float d = realDensity(pos, hf, shape, wind);
            [branch] if (d > 0.002) {
                float od = 0.0;
                [unroll] for (int j = 1; j <= 4; j++) {
                    float3 lp = pos + sun * (j * j * 32.0);
                    float lh = (lp.y - base) / thickness;
                    float ls = realShape(lp, lh, w, wind);
                    od += (j < 2 ? realDensity(lp, lh, ls, wind) * step(1e-5, ls) : ls * 0.6) * (j * 2 - 1) * 32.0;
                }
                // The first term lights the edges towards the sun from behind; the others stand
                // for light scattered often.
                float direct = exp(-od * CLOUD_SIGMA) * (fwd * 0.7 + back * 0.3) +
                               exp(-od * CLOUD_SIGMA * 0.25) * 0.45 * lerp(fwd, 1.0, 0.6) +
                               exp(-od * CLOUD_SIGMA * 0.06) * 0.18;
                float powder = lerp(1.0 - exp(-d * 12.0), 1.0, saturate(mu * 0.5 + 0.5));
                float skyLit = lerp(0.35, 1.0, saturate(hf * 1.4)) * lerp(1.0, 0.7, saturate(d));
                float3 light = sunLight * direct * powder + ambient * skyLit * 1.1;
                float stepT = exp(-CLOUD_SIGMA * d * dt);
                float absorbed = transmittance * (1.0 - stepT);
                scattered += absorbed * light;
                depthSum += absorbed * t;
                depthWeight += absorbed;
                transmittance *= stepT;
            }
            t += dt;
        }
        if (transmittance < 0.02) break;
    }
    if (transmittance < 0.02) transmittance = 0.0;
    // Far clouds dissolve into the horizon haze.
    float fade = exp(-t0 / 22000.0) * smoothstep(0.012, 0.07, rd.y);
    scattered *= fade;
    transmittance = lerp(1.0, transmittance, fade);
    float cirrus = realCirrus(rd, cam, wind);
    scattered += transmittance * cirrus * (sunLight * (0.35 + 0.25 * min(fwd, 3.0)) + ambient * 0.6);
    transmittance *= 1.0 - cirrus;

    float hit = depthWeight > 1e-3 ? depthSum / depthWeight : t0;
    o.color = float4(scattered, transmittance);
    o.hit = hit / 16.0;
    float4 kept;
    if (u_Pass0.x < 1.0 && cloudHistory(rd, hit, kept)) o.color = lerp(kept, o.color, u_Pass0.x);
    return o;
}

// The cloud image from the marched quarter of its pixels (s0, their distance s1) and last frame's
// image (s5): only the marched pixel of each 2 x 2 takes in something new, the others move along.
//   u_Pass0.x = share of the new, 1 = no history; u_Pass0.zw = texel of the quarter image
//   u_Pass1.xy = the marched pixel of each 2 x 2, w as above
float4 PS_CloudsKeep(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float2 pixel = floor(vpos);
    float2 cell = floor(pixel * 0.5);
    float4 marchedUV = float4((cell + 0.5) * u_Pass0.zw, 0, 0);
    float3 rd = viewToWorldDir(normalize(viewPosition(uv, 1.0)));
    float4 kept;
    bool known = cloudHistory(rd, tex2Dlod(s1, marchedUV).r * 16.0, kept);
    float4 smooth = tex2Dlod(s0, float4(((pixel - u_Pass1.xy) * 0.5 + 0.5) * u_Pass0.zw, 0, 0));
    if (u_Pass0.x >= 1.0 || !known) return smooth;
    float2 at = abs(pixel - cell * 2.0 - u_Pass1.xy);
    return at.x + at.y > 0.5 ? kept : lerp(kept, tex2Dlod(s0, marchedUV), u_Pass0.x);
}

// The clouds over a colour of the game's sky (what the look hides of the game's own).
float3 cloudsOver(float3 sky, float4 cloud) {
    return sky * lerp(1.0, cloud.a, u_Clouds.x) + cloud.rgb * lerp(1.0, 0.45, u_Sky.y) * u_Clouds.x;
}

// ---------------------------------------------------------------------------------
// Surfaces: grass, wet roads, puddles, water. The masks are shared by the reflection
// pass and the lighting pass.
// ---------------------------------------------------------------------------------
float grassMask(float3 c, float3 nWorld, float emissive) {
    float greenness = (c.g - max(c.r, c.b)) / max(c.g, 1e-3);
    return smoothstep(0.22, 0.42, greenness) * smoothstep(0.55, 0.85, nWorld.y) * (1.0 - emissive) * step(c.g, 0.6);
}

float puddleMask(float3 world, float flatness, float grass) {
    if (u_Weather.z <= 0.0) return 0.0;
    float n = noise2(world.xz * 0.16) * 0.65 + noise2(world.xz * 0.55 + 13.0) * 0.35;
    float threshold = 0.8 - u_Weather.z * 0.32;
    return smoothstep(threshold, threshold + 0.18, n) * flatness * (1.0 - grass) * saturate(u_Weather.x * 2.0);
}

// How far a point may sit from the water plane at `level` and still be on it.
// The reconstructed height is exact to a few cm out to 400 m and more: the depth is 24 bit,
// view z is FP16 (0.05 % steps), and since 1.3.1 neither half a pixel (rays tilted, flat
// ground sank with distance) nor the z-fight snap (lifted flat ground by one row) bend it.
// Before, the tolerance had to grow with the camera height and still lost the water far out
// or near the camera: a "chunk" around the car looked different from the rest, and the mask
// flipped row by row at its edge (stripes). The ground is 1.00 m above the water blocks.
float waterTolerance(float level) {
    return clamp(0.15 + abs(cameraWorld().y - level) * 0.001, 0.15, 0.4);
}

// How far one step of the depth moves a point at `uv` up or down in the world: the stored view z
// (FP16: 11 significant bits, a step of up to 0.1 % of z, half of it as rounding) and, further out,
// the game's 24-bit depth itself (near plane 0.2 m: a step of z^2 x 3e-7, 1.2 m at 2 km, 19 m at
// 8 km). Far out from a high camera that is more than any tolerance above: the plane test failed
// row by row, and the sea came out as horizontal streaks of the game's grey water and of
// reflections that started from the stepped depth (my screens 195-197: y off by 30 m and more in
// rows from a camera 7.8 km up). viewPosition(uv, 1) is the view ray at z = 1: its world y is how
// much y changes with z.
float depthStepHeight(float2 uv, float z) {
    return z * (0.0006 + z * 3e-7) * abs(viewToWorldDir(viewPosition(uv, 1.0)).y);
}

// How well a point lies on the game's water (u_Water.z = 1): 1 on it, 0 off it. `level` = the
// water height it was compared with.
float waterLevelMatch(float3 world, out float level) {
    level = abs(world.y - u_Water.x) < abs(world.y - u_Water.y) ? u_Water.x : u_Water.y;
    float tol = waterTolerance(level);
    return smoothstep(tol, tol * 0.6, abs(world.y - level));
}

// Far away the water goes back to the game's own (1.5 - 2.5 km): from high above (my capture 326,
// 7.6 km up) our waves, reflections and clear water came out as blotches and grey patches on a pool a
// hundred pixels wide (the waves far finer than a pixel, the reflection's trace and the depth coarse),
// where the game's water was clean.
float waterNear(float dist) { return saturate((2500.0 - dist) / 1000.0); }

// Where the view ray `rd` (world) meets the water plane at `level`: exact, unlike the depth.
float3 waterSurface(float3 rd, float level, float3 fallback) {
    float3 cam = cameraWorld();
    float t = (level - cam.y) / (abs(rd.y) > 1e-4 ? rd.y : -1e-4);
    return t > 0.0 ? cam + rd * t : fallback;
}

// Open water (TMUF Island/Bay/Coast): flat, blue.
float waterMask(float3 c, float3 nWorld, float3 world, float z, float emissive) {
    if (u_Weather.w <= 0.0 || u_Water.z == 0.0) return 0.0;
    // With the game's materials (u_Mat.x) the material says what is water (PS_Lighting): by height
    // alone the flat beach at sea level was water too, its edge cut by the depth's rows into a comb
    // (my screen 205).
    float level = smoothstep(0.93, 0.99, nWorld.y) * (1.0 - emissive) * u_Weather.w * (u_Water.z > 0.5 ? 1.0 - u_Mat.x : 1.0);
    if (u_Water.z > 0.5) {
        // The game tells where its water is (the height its own water shaders use): every
        // flat surface at that height is water - pools, rivers, the sea.
        // Far away the depth gets too coarse to tell the water from the ground 1 m above
        // (measured exact to 400 m and more since the D3D9 pixel centre is used).
        float waterY;
        return waterLevelMatch(world, waterY) * saturate((600.0 - z) / 150.0) * level;
    }
    // Without the engine hooks: guess from the colour.
    float blue = (c.b - max(c.r, c.g * 0.8)) / max(c.b, 1e-3);
    return smoothstep(0.15, 0.35, blue) * level;
}

// Expanding rings where raindrops hit standing water. Returns the surface slope.
float2 rippleSlope(float2 xz, float t) {
    float2 g = 0;
    [loop] for (int k = 0; k < 2; k++) {
        float2 q = xz * 2.3 + k * 3.71;
        float2 cell = floor(q);
        float2 f = frac(q) - 0.5;
        float h = hash12(cell + k * 17.0);
        float2 center = (float2(h, hash12(cell + 5.3)) - 0.5) * 0.4;
        float phase = frac(t * 1.2 + h * 7.0);
        float2 d = f - center;
        float dl = length(d);
        float x = dl - phase * 0.5;
        float wave = cos(x * 45.0) * exp(-x * x * 300.0) * (1.0 - phase);
        g += d / max(dl, 1e-3) * wave;
    }
    return g * 0.3;
}

// Open water's waves: three layers of one tiling wave field (s12, waterfx::buildWaves: a few
// hundred waves of random direction and length, r g = slope, b = 1 when bound), each turned, sized
// and drifting its own way: 56, 21 and 7.3 m tiles at 0, 67 and -138 degrees, so the sum doesn't
// repeat where one could see it. Before, four even cosines (7 m and shorter) made a regular checker
// far out and looked too small and too close together (my screens 189-194).
// Read with the pixel's footprint on the water (`rd` = view ray, `dist` = its length): across the
// view a pixel is `px` wide, along it px / |rd.y| long. The mips and anisotropic filtering average
// the waves a pixel can't show: far out the water calms down instead of aliasing into streaks.
float2 waveLayer(float2 xz, float2 cs, float tile, float2 drift, float4 fp) {
    float2x2 turn = float2x2(cs.x, -cs.y, cs.y, cs.x) / tile;
    float4 w = tex2Dgrad(s12w, mul(turn, xz) + drift, mul(turn, fp.xy * fp.w), mul(turn, float2(-fp.y, fp.x) * fp.z));
    return mul((w.rg * 2.0 - 1.0) * w.b, float2x2(cs.x, -cs.y, cs.y, cs.x)); // back to the world's axes
}

// fp = the view's direction on the water (xy), the pixel's width across it (z) and length along it (w).
// u_Wave: x the slope, y 1 / the size (a third layer of 7.3 m tiles is gone: its waves read as micro-ripples). Stadium's pools are small and
// sheltered: a gentle swell twice as long, a third of the slope, the fine layer nearly gone (the
// sea's waves there looked like many small squiggles, my screens 206-216); the sea keeps 1, 1, 1.
// u_Wave.w: the waves' pace (0 = 1). Stadium's pools 0.4: four times as long, the drift in metres
// would have been four times as fast too.
float2 waveSlope(float2 xz, float t, float3 rd, float dist) {
    t *= u_Wave.w > 0.0 ? u_Wave.w : 1.0;
    float px = dist * 2.0 * u_Wave.y / (abs(u_Proj.y) * u_Screen.y);
    float4 fp = float4(normalize(rd.xz + float2(1e-5, 0.0)), px, px / max(abs(rd.y), 0.02));
    xz *= u_Wave.y;
    // The second, shorter layer's share falls with the pace (pools 0.4: 0.16): in the pools the long
    // swell only, its waves 10 - 110 m (my screens 336/337: still small waves, no large ones).
    float pace = u_Wave.w > 0.0 ? u_Wave.w : 1.0;
    float2 g = waveLayer(xz, float2(1.0, 0.0), 56.0, t * float2(0.016, 0.006), fp) * 0.6;
    g += waveLayer(xz, float2(0.391, 0.921), 21.0, t * float2(-0.02, 0.028), fp) * (0.45 * pace * pace);
    return g * (0.35 * u_Wave.x);
}

// Short grass blades seen through a few height layers (parallax), swaying in the wind.
// Returns a brightness factor for the grass albedo.
float grassBlades(float3 ground, float3 rd, float t) {
    const float H = 0.09;
    float cosView = max(-rd.y, 0.12);
    [loop] for (int k = 0; k < 6; k++) {
        float h = H * (1.0 - (k + 0.5) / 6.0);
        float3 p = ground - rd * (h / cosView);
        float2 q = p.xz / 0.04;
        float2 cell = floor(q);
        float2 f = frac(q);
        float r1 = hash12(cell), r2 = hash12(cell + 7.31);
        float bladeH = H * (0.5 + 0.5 * r1);
        if (h < bladeH) {
            float k01 = h / bladeH;
            float2 sway = float2(sin(t * 1.9 + cell.x * 0.37 + cell.y * 0.11), cos(t * 1.4 + cell.y * 0.29)) * (0.1 + 0.25 * u_Nature.z) * k01 * k01;
            float2 center = 0.5 + (float2(r1, r2) - 0.5) * 0.5 + sway;
            float width = 0.3 * (1.0 - k01 * 0.85);
            if (length(f - center) < width) return lerp(0.62, 1.22, k01) * (0.9 + 0.2 * r2);
        }
    }
    return 0.5; // looking between the blades: shaded ground
}

float3 grassDetail(float3 c, float3 world, float3 rd, float dist, float mask) {
    // Patches of fresher and drier grass.
    float n = noise2(world.xz * 0.045) * 0.6 + noise2(world.xz * 0.17 + 7.0) * 0.4;
    float detail = u_Nature.x;
    float3 g = c * lerp(1.0 - 0.2 * detail, 1.0 + 0.18 * detail, n);
    g = lerp(g, g * float3(1.18, 1.06, 0.72), smoothstep(0.62, 0.85, n) * 0.5 * detail);
    // Mowing stripes, 8 m wide along the block grid. Like real mowed grass they swap
    // bright and dark depending on which way you look along them.
    if (u_Nature.y > 0.0) {
        float stripe = clamp(sin(world.x * PI / 8.0) * 1.6, -1.0, 1.0); // soft edges (a hard line ran ahead of the car)
        float2 v = normalize(rd.xz + 1e-4);
        g *= 1.0 + (stripe * v.y * 0.15 + 0.02) * u_Nature.y;
    }
    if (u_Nature.x > 0.0) {
        float footprint = dist * 2.0 / (abs(u_Proj.y) * u_Screen.y); // metres per pixel
        // Tufts and clumps (visible from the chase camera, out to ~90 m), faded out before
        // they would shimmer.
        float tufts = noise2(world.xz * 2.2 + 3.3) * 0.6 + noise2(world.xz * 7.0 + 1.1) * 0.4;
        g *= lerp(1.0, lerp(0.62, 1.25, tufts), u_Nature.x * smoothstep(0.12, 0.04, footprint));
        // Blades close to the camera.
        // A long fade (a hard edge ~30 m ahead of the car showed where they stopped).
        float fade = smoothstep(0.085, 0.02, footprint);
        if (fade > 0.0) g *= lerp(1.0, grassBlades(world, rd, u_Proj2.z), fade * u_Nature.x);
    }
    return lerp(c, g, mask);
}

// Snow lying on everything that faces up: snow fields on the grass and open ground, a
// thin, even layer on the track and everything built (thicker in soft drifts) so the road
// stays readable, little on painted surfaces (cars, coloured borders), none on lights,
// water and steep walls. Returns the coverage; `snow` is the snow's colour before the
// scene's lighting. Only the surface itself decides: nothing pops in while driving.
// How deep the wind piled the snow here (0..1): long drifts, heaps and smaller mounds.
float snowPile(float2 xz) {
    return noise2(xz * 0.06 + 3.0) * 0.5 + noise2(xz * 0.21 + 7.0) * 0.32 + noise2(xz * 0.8 + 1.0) * 0.18;
}

// Height of the snow's surface (m): the piles, wind ripples and, close up, small lumps.
float snowHeight(float2 xz, float near) {
    float h = snowPile(xz) * 0.8;
    h += sin(dot(xz, float2(0.8, 0.6)) * 3.0 + noise2(xz * 0.5) * 6.0) * 0.008 * near;
    h += (noise2(xz * 2.5 + 5.0) - 0.5) * 0.03 * near;
    return h;
}

float snowCover(float3 c, float3 world, float3 nWorld, float dist, float grass, float emissive, float water, out float3 snow) {
    snow = 0;
    float cover = u_Snow.y;
    if (cover <= 0.0) return 0.0;
    float up = smoothstep(0.35, 0.8, nWorld.y);
    // Walls and kerbs facing the wind catch flakes: streaky crusts, more of them low down.
    float facing = saturate(-dot(nWorld.xz, u_Snow.zw) * 1.4) * (1.0 - up) * (1.0 - emissive) * smoothstep(-0.5, 0.0, nWorld.y);
    if (facing > 0.0) {
        float along = dot(world.xz, float2(u_Snow.w, -u_Snow.z));
        float streak = noise2(float2(along * 0.13, world.y * 0.4) + 3.7) * 0.5 + noise2(float2(along * 0.5, world.y * 1.3)) * 0.3 +
                       noise2(float2(along * 1.9, world.y * 2.9) + 7.0) * 0.2;
        float pk = max(c.r, max(c.g, c.b));
        float painted = smoothstep(0.3, 0.55, (pk - min(c.r, min(c.g, c.b))) / max(pk, 1e-3)); // flags, signs
        float crust = smoothstep(0.45, 0.9, streak) * facing * cover * 0.3 * (1.0 - 0.6 * painted);
        if (up <= 0.0) {
            snow = float3(0.84, 0.88, 0.95) * lerp(0.7, 1.0, saturate(luma(c) * 4.0));
            return crust;
        }
    }
    if (up <= 0.0) return 0.0;
    float peak = max(c.r, max(c.g, c.b));
    float sat = (peak - min(c.r, min(c.g, c.b))) / max(peak, 1e-3);
    float built = 1.0 - grass;
    float colourful = smoothstep(0.3, 0.55, sat) * built;
    // Piles: below full cover the wind heaps the snow into drifts and mounds with bare
    // ground between them (a little more bare on the track than on the grass); at 1 it
    // closes into a blanket. Far away the piles blend into their average (no shimmer).
    float pile = lerp(snowPile(world.xz), 0.5, smoothstep(80.0, 200.0, dist));
    float t = 0.85 - cover * 0.8 + 0.03 * built; // 0.5: about half the ground
    float depth = saturate((pile - t) / 0.2);
    // Painted surfaces (the blue track edges, signs) get less, not none.
    float mask = saturate(smoothstep(0.0, 0.45, depth) * lerp(1.0, 0.6, colourful) * up * (1.0 - emissive) * (1.0 - water));
    if (mask <= 0.0) return 0.0;
    // Relief: the snow surface lit from the light's side (the sun, or the sky's brighter side),
    // the small lumps only close up (no shimmer far away).
    float near = 1.0 - smoothstep(12.0, 45.0, dist);
    float2 e = float2(0.06, 0.0);
    float h0 = snowHeight(world.xz, near);
    float2 grad = float2(snowHeight(world.xz + e.xy, near) - h0, snowHeight(world.xz + e.yx, near) - h0) / e.x;
    float2 light = u_SunView.w > 0.5 && length(u_SunWorld.xz) > 0.05 ? normalize(u_SunWorld.xz) : float2(0.6, 0.8);
    float relief = clamp(dot(grad, light) * lerp(1.2, 3.0, near), -0.35, 0.3);
    // Thickness: where a pile ends the snow has an edge, its lit rim and its shaded flank.
    float edge = mask * (1.0 - mask) * 4.0;
    float shade = 1.0 + relief - edge * 0.18;
    // The game's own light and shadow on the surface carry over (dimmed snow in its shade).
    shade *= lerp(0.72, 1.0, saturate(luma(c) * 4.0));
    snow = float3(0.86, 0.9, 0.96) * shade;
    return saturate(mask + edge * 0.15);
}


// The player's car for the snow: inside a car-sized box (as onCar) and clearly above the road
// under it. The road is what the screen shows beside the car right now: points left and right
// of it and behind it, each a surface facing up and lower than the car, carried on as a plane (its
// point and normal) to under the pixel. The highest of them is the road: a pool, the grass or
// a drop beside a platform is lower and loses (the lowest one made the whole box "car" there:
// a bare black rectangle in the snow), and a banked turn's plane runs on under the car.
// Nothing found (or the point found is the road itself): nothing is masked.
float carBody(float3 world) {
    float z0 = tex2Dlod(s1, float4(0.5, 0.6, 0, 0)).w;
    float z1 = tex2Dlod(s1, float4(0.5, 0.65, 0, 0)).w;
    float z2 = tex2Dlod(s1, float4(0.5, 0.7, 0, 0)).w;
    float z = min(z0, min(z1, z2));
    float3 fwd = viewToWorldDir(float3(0, 0, 1));
    // Any camera that looks along the road, also steeply down (the road check below tells a
    // car from the road).
    if (z < 1.5 || z > 16.0 || abs(fwd.y) > 0.95) return 0.0;
    float3 tail = worldPosition(viewPosition(float2(0.5, z == z0 ? 0.6 : (z == z1 ? 0.65 : 0.7)), z));
    fwd = normalize(float3(fwd.x, 0.0, fwd.z));
    float3 side = float3(fwd.z, 0.0, -fwd.x);
    // The point is the rear in a chase view, the cockpit from above: the box covers both.
    float3 centre = tail + fwd * 0.9;
    float3 d = world - centre;
    float along = dot(d, fwd), across = dot(d, side);
    float box = smoothstep(3.7, 3.4, abs(along)) * smoothstep(1.5, 1.25, abs(across));
    if (box <= 0.0 || d.y > 2.0) return 0.0;
    float none = -1e5;
    float road = none, roadAtTail = none;
    // Left and right of the car, and on the road just behind it (between walls, on the start
    // podium, the sides only show walls or the ground far below).
    [loop] for (int k = 0; k < 6; k++) {
        float3 q = k < 4 ? centre + side * (k == 0 || k == 2 ? -2.2 : 2.2) + fwd * (k < 2 ? -1.0 : 1.8)
                         : centre + side * (k == 4 ? -0.6 : 0.6) - fwd * 4.3;
        q.y = tail.y - 0.8;
        float3 v = worldToViewDir(q - cameraWorld());
        if (v.z < 0.3) continue;
        float2 quv = projectToUV(v);
        if (any(quv < 0.0) || any(quv > 1.0)) continue;
        float4 snd = tex2Dlod(s1, float4(quv, 0, 0));
        if (snd.w >= SKY_Z) continue;
        float3 pw = worldPosition(viewPosition(quv, snd.w));
        float3 nw = viewToWorldDir(snd.xyz);
        float3 o = pw - centre;
        bool onTheCar = abs(dot(o, side)) < 1.3 && abs(dot(o, fwd)) < 2.8;
        // The road is at most a car's height below the point found: the ground below a raised
        // block is not (it turned the block's edge into a bare rectangle).
        if (onTheCar || nw.y < 0.7 || pw.y > tail.y - 0.35 || pw.y < tail.y - 1.6) continue;
        // The sample's plane, carried on to under this pixel and under the point found.
        road = max(road, pw.y - dot(nw.xz, world.xz - pw.xz) / nw.y);
        roadAtTail = max(roadAtTail, pw.y - dot(nw.xz, tail.xz - pw.xz) / nw.y);
    }
    // The point found must be the car, not the road (or something low on it).
    if (road <= none || tail.y < roadAtTail + 0.25) return 0.0;
    return box * smoothstep(road + 0.15, road + 0.3, world.y);
}

// Any camera (replays, the free and TV cameras, ghosts): snow doesn't settle on the top of a
// small object on the road, a car. Around the point (3 m out, eight directions) the ground
// lies 0.3 - 1.8 m lower wherever the screen shows it; a bigger surface (the road, a block,
// a wall's top running on) has something at its own height in one of them. Directions
// hidden behind the object itself say nothing.
float smallObject(float3 world, float dist) {
    if (dist > 90.0) return 0.0;
    float lower = 0.0;
    [loop] for (int k = 0; k < 8; k++) {
        float s, c;
        sincos(k * 0.7853982, s, c);
        float3 q = world + float3(c * 3.0, -0.8, s * 3.0);
        float3 v = worldToViewDir(q - cameraWorld());
        if (v.z < 0.3) continue;
        float2 quv = projectToUV(v);
        if (any(quv < 0.0) || any(quv > 1.0)) continue;
        float4 snd = tex2Dlod(s1, float4(quv, 0, 0));
        if (snd.w >= SKY_Z) return 0.0;      // nothing below: a block's edge, not a car
        float3 pw = worldPosition(viewPosition(quv, snd.w));
        if (length(pw.xz - q.xz) > 1.2) continue; // hidden (behind the object itself) or far off
        float dy = world.y - pw.y;
        if (dy < 0.3 || dy > 1.8) return 0.0;
        lower += 1.0;
    }
    return lower >= 4.0 ? 1.0 : 0.0;
}

// The player's car, found like the spray does (the closest surface just below the screen
// centre, where the chase camera keeps it): 1 inside a car-sized box above the road. Snow
// doesn't settle on a car doing 300 km/h, and the road under it keeps its snow.
float onCar(float3 world) {
    float z0 = tex2Dlod(s1, float4(0.5, 0.6, 0, 0)).w;
    float z1 = tex2Dlod(s1, float4(0.5, 0.65, 0, 0)).w;
    float z2 = tex2Dlod(s1, float4(0.5, 0.7, 0, 0)).w;
    float z = min(z0, min(z1, z2));
    float3 fwd = viewToWorldDir(float3(0, 0, 1));
    if (z < 1.5 || z > 16.0 || abs(fwd.y) > 0.45) return 0.0;
    float3 tail = worldPosition(viewPosition(float2(0.5, z == z0 ? 0.6 : (z == z1 ? 0.65 : 0.7)), z));
    fwd = normalize(float3(fwd.x, 0.0, fwd.z));
    float3 d = world - (tail + fwd * 1.6);
    float along = abs(dot(d, fwd)), across = abs(dot(d, float3(fwd.z, 0.0, -fwd.x)));
    return smoothstep(2.7, 2.3, along) * smoothstep(1.4, 1.1, across) * smoothstep(-0.72, -0.6, d.y) * smoothstep(-2.0, -1.6, -d.y);
}

// The colour of driving snow: the overcast light, whitened.
float3 snowHaze(float3 sky) {
    return luma(sky) * float3(0.95, 0.97, 1.0) * 1.25 + 0.02;
}

// Snow glinting in the sun: single crystals catch it, a few at a time, changing with the
// view. `lit` = direct sun on the surface.
float3 snowSparkle(float3 world, float3 rd, float dist, float lit) {
    if (lit <= 0.0 || dist > 30.0) return 0;
    float2 cell = floor(world.xz * 30.0);
    float h = hash12(cell + floor(rd.xz * 40.0) * 0.37);
    return u_SunColor.rgb * step(0.996, h) * lit * 3.0 * (1.0 - dist / 30.0);
}

// Distant snow: soft flakes drifting on three cylinders around the camera (12 - 30 m),
// beyond the snow particles. Returns the coverage.
float snowVeil(float3 rd, float sceneDist) {
    float az = atan2(rd.x, rd.z);
    float horiz = max(sqrt(saturate(1.0 - rd.y * rd.y)), 0.05);
    float elevation = rd.y / horiz;
    float mppScale = 2.0 / (abs(u_Proj.y) * u_Screen.y); // metres per pixel at 1 m
    float t = u_Proj2.z;
    float acc = 0.0;
    [loop] for (int l = 0; l < 3; l++) {
        float d = l == 0 ? 12.0 : (l == 1 ? 19.0 : 30.0);
        if (sceneDist > d) {
            float2 q = float2(az * d, elevation * d);
            q.x += t * u_Nature.z * (2.0 + l) + sin(q.y * 0.7 + t * 0.9 + l) * 0.3; // drifting
            q.y += t * (1.1 + l * 0.15);                                              // falling
            float2 cellSize = float2(0.55, 0.55);
            float2 cell = floor(q / cellSize);
            float2 f = frac(q / cellSize) - 0.5;
            float h = hash12(cell + l * 17.0);
            if (h < saturate(u_Snow.x * 0.5) * 0.9) {
                float2 centre = float2(frac(h * 91.7), frac(h * 47.3)) * 0.6 - 0.3;
                float size = max(0.012, d * mppScale * 0.8) / cellSize.x;
                float r = length(f - centre) / size;
                acc += saturate(1.2 - r) * (0.75 - l * 0.18);
            }
        }
    }
    return saturate(acc);
}

// Distant rain: streaks on three cylinders around the camera (13 - 32 m away), beyond the
// rain particles, hidden behind closer geometry. Returns the streak coverage.
float rainStreaks(float3 rd, float sceneDist) {
    float az = atan2(rd.x, rd.z);
    float horiz = max(sqrt(saturate(1.0 - rd.y * rd.y)), 0.05);
    float elevation = rd.y / horiz;
    float mppScale = 2.0 / (abs(u_Proj.y) * u_Screen.y); // metres per pixel at 1 m
    float acc = 0.0;
    [loop] for (int l = 0; l < 3; l++) {
        float d = l == 0 ? 13.0 : (l == 1 ? 20.0 : 32.0);
        if (sceneDist > d) {
            float2 q = float2(az * d, elevation * d);
            q.x += q.y * 0.12 * u_Nature.z;            // wind slant
            q.y += u_Proj2.z * (7.5 + l * 0.6);        // falling
            float2 cellSize = float2(0.16, 1.25);
            float2 cell = floor(q / cellSize);
            float2 f = frac(q / cellSize);
            float h = hash12(cell + l * 31.0);
            if (h < u_Weather.y * 0.85) {
                // Everything else about the drop comes from the same hash.
                float h2 = frac(h * 97.31), h3 = frac(h * 57.17), h4 = frac(h * 23.93);
                float width = max(0.0012, d * mppScale * 0.75);
                float dx = abs(f.x - (0.2 + 0.6 * h2)) * cellSize.x;
                float len = 0.3 + 0.4 * h3;
                float y0 = h4 * (1.0 - len);
                float inY = smoothstep(y0, y0 + 0.08, f.y) * smoothstep(y0 + len, y0 + len - 0.12, f.y);
                acc += saturate(1.0 - dx / width) * (0.0012 / width) * inY * (0.8 - l * 0.2);
            }
        }
    }
    return acc;
}

// Under a night sky: the haze between the camera and the sky in direction `d`, as the lighting pass's
// aerial perspective puts it over the far water and ground (its colour, after their night darkening).
// The custom sky had none: the sea ended in a hard line, a pale band under a black sky (my screens
// 189-191). rgb = its colour, a = how much (0 by day).
float horizonGlow(float y) {
    return 0.6 * exp(-abs(y) * 22.0);
}

float4 nightHaze(float3 d, float daylight, float4 skyAvg) {
    float falloff = max(u_Atmo.y * 0.012, 1e-4);
    float haze = (u_Atmo.x * 0.0009 + u_Snow.x * 0.005) * u_Sky3.w * exp(-u_UpView.w * falloff) / (max(d.y, 1e-4) * falloff);
    float3 fog = lerp(u_SkyColor.rgb * 0.7 * (0.3 + 0.7 * daylight), skyAvg.rgb, skyAvg.a * 0.75);
    fog = lerp(fog, luma(fog) * float3(0.55, 0.72, 1.0), u_Sky.y * 0.55) * lerp(1.0, 0.16, u_Sky.y);
    // Our sky's own colour just above the horizon (the environment, s7): a grey haze over a dark blue
    // night made a flat stripe with an edge above and below (my screen 246).
    // The starry night (sky mode 2): its colour at the horizon worked out, not read from the map: the
    // map's clouds alias along the horizon (512 texels around), and that grain ran up the haze as
    // vertical bars over the sky and the far sea (my screens 258, 259, 266). The other skies read it.
    float4 e = 1.0;
    if (abs(u_Sky.x - 2.0) < 0.5) e = float4((nightDusk(d) * saturate(u_Sky.y * 1.5) + 0.006) * u_Sky.w, 0.0);
    else if (u_Sky.x > 0.5) e = tex2Dlod(s7e, float4(skyEnvUV(normalize(float3(d.x, 0.01, d.z) + 1e-5)), 0, 0));
    fog = lerp(e.rgb, fog, e.a);
    // At least a glow along the horizon, whatever the haze setting: with little haze (Horizon) the
    // night sky met the sea in a hard straight line, where the game's own night has a soft band
    // (my screens 204, 233/234). A few degrees high, up to 60 %.
    return float4(fog, max(1.0 - exp(-haze), horizonGlow(d.y)) * u_Sky.y);
}

float3 skyReflection(float3 r, float4 skyAvg, float daylight) {
    float3 zenith = u_SkyColor.rgb * (0.2 + 0.8 * daylight) * 0.8;
    return lerp(skyAvg.rgb, zenith, saturate(r.y * 1.5));
}

// A ray mirrored up from the water can't meet the water: a hit there is the depth's steps (the
// stepped depth lies in front of the plane in places). The game's water material says so at any
// distance; the plane test alone failed far out in rows (FP16 depth), and the sea mirrored itself
// in grey fans and shards around the islands (my screen 196).
bool reflectsWater(float2 quv, float sceneZ) {
    float level;
    return tex2Dlod(s13, float4(quv, 0, 0)).b > 0.5 || waterLevelMatch(worldPosition(viewPosition(quv, sceneZ)), level) > 0.1;
}

// Far water reflections (WaterFarReflections, u_Pass0.x of PS_Reflect): the reflection on the
// game's water (Clean water, on the exact plane), traced to the screen's edge. The general trace
// below ends after 120 m, and after only 40 m on water 10 m from the camera: the stands, the
// floodlight masts and the gates across a pool were never reached, and the water showed the
// plain sky where they stood. Here the ray runs up to 1.5 km and is clipped to the screen, then
// stepped evenly on screen (1 / z interpolated): far objects get as many steps as near ones.
// p = start on the water (view), r = mirrored direction (view).
float4 traceWaterFar(float3 p, float3 r, float noise, float steps) {
    float tMax = 1500.0 * u_Water.w;
    // Ending short of the camera's near plane (looking steeply down, the ray comes back).
    if (r.z < 0.0) tMax = min(tMax, (p.z - 0.3) / -r.z);
    float3 e = p + r * tMax;
    float2 uv0 = projectToUV(p);
    float2 dir = projectToUV(e) - uv0;
    float k0 = 1.0 / p.z, k1 = 1.0 / e.z;
    // Clipped to the screen: past its edge there is nothing to mirror (the sky takes over).
    float2 room = abs(dir) > 1e-6 ? (step(0.0, dir) - uv0) / dir : 1e6;
    float sEnd = saturate(min(room.x, room.y));
    dir *= sEnd;
    k1 = lerp(k0, k1, sEnd);
    float sPrev = 0.0;
    float zPrev = p.z;
    [loop] for (int i = 1; i <= (int)steps; i++) {
        float x = (i - 1 + noise) / steps;
        // Somewhat finer near the start: where things stand in the water, their mirror image
        // meets them.
        float s = x * (0.5 + 0.5 * x);
        float2 quv = uv0 + dir * s;
        float rayZ = 1.0 / lerp(k0, k1, s);
        float sceneZ = tex2Dlod(s1, float4(quv, 0, 0)).w;
        float delta = rayZ - sceneZ;
        // Only what stands above the water can be mirrored in it (as below).
        if (delta > 0.0 && reflectsWater(quv, sceneZ)) delta = -1.0;
        float t = length(viewPosition(quv, rayZ) - p);
        // The ray's depth changes by a long way in one step across the screen: a thin mast or a
        // banner's rim fell between two steps and the mirror image came out in dashes and holes.
        // The window for a hit is the step's own depth change; a ray that went behind a surface
        // is dropped below (the depth jump at the hit).
        if (delta > 0.0 && delta < 0.4 + t * 0.1 + abs(rayZ - zPrev)) {
            // Refine between the last two steps.
            float a = sPrev, b = s;
            [unroll] for (int k = 0; k < 6; k++) {
                float m = (a + b) * 0.5;
                if (1.0 / lerp(k0, k1, m) - tex2Dlod(s1, float4(uv0 + dir * m, 0, 0)).w > 0.0) b = m; else a = m;
            }
            quv = uv0 + dir * b;
            rayZ = 1.0 / lerp(k0, k1, b);
            t = length(viewPosition(quv, rayZ) - p);
            // Clean water: only what faces the ray, met without a jump in the depth (else the
            // ray passed behind it and goes on).
            float4 hitNd = tex2Dlod(s1, float4(quv, 0, 0));
            if (dot(hitNd.xyz, r) > 0.0 || rayZ - hitNd.w > 0.1 + t * 0.03) {
                sPrev = s;
                zPrev = rayZ;
                continue;
            }
            // Fades over the outer 12 % of the screen (a quarter before: what stood near the screen's
            // sides barely mirrored in the water, my screen 340; 8 % made a visible edge).
            float edge = min(min(quv.x, 1.0 - quv.x), min(quv.y, 1.0 - quv.y));
            float confidence = saturate(edge * 8.0) * saturate((1.0 - t / tMax) * 3.0);
            float3 hit = toLinear(tex2Dlod(s0, float4(quv, 0, 0)).rgb);
            // Light sources stay bright in the reflection.
            float peak = max(hit.r, max(hit.g, hit.b));
            hit *= 1.0 + u_Rays.w * 0.5 * smoothstep(0.75, 1.0, peak) * u_Engine.z;
            return float4(hit, confidence);
        }
        sPrev = s;
        zPrev = rayZ;
    }
    return 0;
}

// ---------------------------------------------------------------------------------
// Screen-space reflections (half res) for wet roads, puddles and water.
//   s0 = scene colour (sRGB), s1 = full normal/depth, s2 = half normal/depth
//   out.rgb = reflected colour (linear), out.a = hit confidence
// ---------------------------------------------------------------------------------
float4 PS_Reflect(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float4 nd = tex2Dlod(s2, float4(uv, 0, 0));
    if (nd.w >= SKY_Z) return 0;
    float3 nWorld = viewToWorldDir(nd.xyz);
    bool glossy = (u_Weather.x > 0.0 || u_Nature.w > 0.0) && nWorld.y > 0.5;
    // The game's water material (with its height known) is water whatever the normal rebuilt from
    // the depth says: far out that normal tilts with the depth's steps, row by row (streaks).
    bool matWater = u_Water.z > 0.5 && tex2Dlod(s13, float4(uv, 0, 0)).b > 0.5;
    bool water = u_Weather.w > 0.0 && u_Water.z != 0.0 && (nWorld.y > 0.9 || matWater);
    if (!glossy && !water) return 0;

    float3 p = viewPosition(uv, nd.w);
    float3 n = nd.xyz;
    // The game's water: start on the exact plane, facing straight up (the stepped depth made
    // the reflection jump row by row).
    bool onWater = false;
    if (water && u_Water.z > 0.5) {
        float waterY;
        float3 world = worldPosition(p);
        float match = max(waterLevelMatch(world, waterY), matWater && (abs(world.y - waterY) < 1.0 + depthStepHeight(uv, nd.w) * 2.0 || nd.w > 600.0) ? 1.0 : 0.0);
        // Clean water: this pass reads the half-res depth, the nearest of each 2x2 pixels, at
        // the 2x2's centre: the point comes out up to half a full-res pixel in front of the plane,
        // above the water by about that pixel's height. From a high camera at mid distance that
        // is more than the tolerance: whole rows of the water missed the plane and traced from
        // the stepped depth, unchecked (horizontal streaks of the ramps in the channels).
        // The ground lies 1 m above the water, well beyond one pixel up to 600 m.
        onWater = match > 0.5 || (u_Water2.x > 0.5 && abs(world.y - waterY) < waterTolerance(waterY) * 0.8 + nd.w / (abs(u_Proj.y) * u_Screen.y) * 1.5 + depthStepHeight(uv, nd.w));
        if (onWater) {
            float3 rdView = normalize(viewPosition(uv, 1.0));
            p = worldToViewDir(waterSurface(viewToWorldDir(rdView), waterY, world) - cameraWorld());
            n = u_UpView.xyz;
        }
    }
    float3 r = reflect(normalize(p), n);
    float maxDist = min(120.0 * u_Water.w, p.z * 1.5 + 25.0);
    // Photo mode (u_Water.w 3): three times the steps and little noise; a still image shows
    // the gaps between coarse steps as dashed lines, and the noise as grain (no TAA to
    // average it).
    // While driving too: without TAA the noise stands still, and 16 coarse steps showed as
    // dashed, grainy reflections that only the photo mode didn't have.
    bool photo = u_Water.w > 1.5;
    // On the game's water the noise stays put from frame to frame (as with TAA off): TAA takes
    // much more of the current frame there (see PS_TAA), too much to average a new step
    // pattern out each frame. The mirror images' edges and the far rim lit and went out from one
    // frame to the next: the water and its reflections trembled with TAA on.
    float noise = (onWater ? frac(52.9829189 * frac(dot(vpos, float2(0.06711056, 0.00583715)))) : ign(vpos)) * (photo ? 0.25 : 0.5);
    float tPrev = 0.05;
    // A polished dry track is a mirror: finer steps so the reflection holds together.
    float steps = (u_Nature.w > 1.0 ? 48.0 : 32.0) * (photo ? 2.0 : 1.0);
    // A ray that comes back towards the camera (looking down at the water from high above) finds
    // nothing it could mirror on screen: what it meets there faces away from it or lies behind what
    // the camera sees, and a hit is the depth's steps (grey fans and shards around the islands, my
    // screen 196). It fades out to the sky between level and 17 degrees towards the camera.
    [branch] if (onWater && u_Water2.x > 0.5 && u_Pass0.x > 0.5) {
        float4 far = traceWaterFar(p, r, noise, steps);
        return float4(far.rgb, far.a * saturate(1.0 + r.z / 0.3));
    }
    [loop] for (int i = 1; i <= (int)steps; i++) {
        float t = (i - 1 + noise) / steps;
        t = t * t * maxDist + 0.1;
        float3 q = p + r * t;
        if (q.z < 0.25) break;
        float2 quv = projectToUV(q);
        if (any(quv < 0.0) || any(quv > 1.0)) break;
        float sceneZ = tex2Dlod(s1, float4(quv, 0, 0)).w;
        float delta = q.z - sceneZ;
        // The ray leaves the exact plane, but the depth of the water around it is stepped
        // (FP16, z-fight snap) and lies in front of the plane in places: the water "hit"
        // itself and mirrored itself in rows (stripes at mid distance). Only what stands
        // above the water can be mirrored in it.
        if (onWater && delta > 0.0 && reflectsWater(quv, sceneZ)) delta = -1.0;
        if (delta > 0.0 && delta < 0.4 + t * 0.1) {
            // Refine between the last two steps.
            float a = tPrev, b = t;
            [unroll] for (int k = 0; k < 6; k++) {
                float m = (a + b) * 0.5;
                float3 qm = p + r * m;
                if (qm.z - tex2Dlod(s1, float4(projectToUV(qm), 0, 0)).w > 0.0) b = m; else a = m;
            }
            quv = projectToUV(p + r * b);
            // Clean water: the ray only hits what faces it, and it meets that surface (no jump in
            // the depth). From above the ray passes under the ramps and bridges over the pools:
            // it came out behind their tops (facing up, away from the ray) or behind their edges,
            // and the water mirrored the tops of the ramps in blotches that came and went with
            // the steps (a noisy, smeared copy of the stands and roads). Those rays go on.
            if (onWater && u_Water2.x > 0.5) {
                float4 hitNd = tex2Dlod(s1, float4(quv, 0, 0));
                if (dot(hitNd.xyz, r) > 0.0 || (p + r * b).z - hitNd.w > 0.1 + b * 0.03) {
                    tPrev = t;
                    continue;
                }
            }
            float edge = min(min(quv.x, 1.0 - quv.x), min(quv.y, 1.0 - quv.y));
            float confidence = saturate(edge * 4.0) * saturate((1.0 - t / maxDist) * 3.0);
            float3 hit = toLinear(tex2Dlod(s0, float4(quv, 0, 0)).rgb);
            // Light sources stay bright in the reflection.
            float peak = max(hit.r, max(hit.g, hit.b));
            hit *= 1.0 + u_Rays.w * 0.5 * smoothstep(0.75, 1.0, peak) * u_Engine.z;
            return float4(hit, confidence);
        }
        tPrev = t;
    }
    return 0;
}

// Pass: the reflections smoothed (half res, s0 = PS_Reflect, u_Pass0.zw = its texel). A 3 x 3 tent
// on the colour weighted by the hit confidence (a miss gives no colour, only its 0). The trace's
// steps and its noise left the edges of what the water mirrors dotted and frayed, the road under a
// bridge grainy, and the half-res pixels showed as stairs (my screens 207-216: on a still frame the
// water looked noisier than the game's own).
float4 PS_ReflectFilter(float2 uv : TEXCOORD0) : COLOR0 {
    float4 sum = 0;
    [unroll] for (int j = -1; j <= 1; j++) {
        [unroll] for (int i = -1; i <= 1; i++) {
            float4 s = tex2Dlod(s0, float4(uv + float2(i, j) * u_Pass0.zw, 0, 0));
            float k = (2.0 - abs(i)) * (2.0 - abs(j));
            sum += float4(s.rgb * s.a, s.a) * k;
        }
    }
    return float4(sum.rgb / max(sum.a, 1e-4), sum.a / 16.0);
}

// ---------------------------------------------------------------------------------
// Pass 4: lighting composite -> HDR (full res)
//   s0 = scene colour (sRGB), s1 = full normal/depth, s2 = AO/shadow (half, blurred),
//   s3 = half normal/depth, s4 = sky average (1x1), s5 = custom sky, s6 = clouds,
//   s8 = reflections (half), s9 = neon light spill (quarter)
// ---------------------------------------------------------------------------------
float3 upsampleOcclusion(float2 uv, float z, float3 n) {
    // Joint bilateral upsample from half resolution.
    float2 halfTexel = u_Screen.zw * 2.0;
    float2 base = (floor(uv / halfTexel - 0.5) + 0.5) * halfTexel;
    float3 sum = 0;
    float wsum = 0, match = 0, nearest = 1e9;
    [loop] for (int j = 0; j < 2; j++) {
        [loop] for (int i = 0; i < 2; i++) {
            float2 suv = base + float2(i, j) * halfTexel;
            float4 nd = tex2Dlod(s3, float4(suv, 0, 0));
            float2 f = 1.0 - abs(uv - suv) / halfTexel;
            // The normals' weight only tells surfaces apart (more than 30 degrees): far away the normals
            // rebuilt from the depth's 2 cm steps (at 250 m) waver by a few degrees from pixel to pixel, and
            // pow(dot, 8) then picked a different one of the four half-res texels for every pixel. Where the
            // half-res shadow was mixed (a wall grazed by a low sun), that drew it as per-pixel noise in
            // vertical streaks (my capture 338, A03 stands, 254 m).
            float m = exp(-abs(nd.w - z) / (0.03 * z + 0.05)) *
                      ((u_ShadowFilter.x > 0.5 ? smoothstep(0.5, 0.85, dot(nd.xyz, n)) : pow(saturate(dot(nd.xyz, n)), 8.0)) + 0.002);
            float w = max(f.x * f.y, 0.001) * m;
            match = max(match, m);
            nearest = min(nearest, nd.w);
            sum += tex2Dlod(s2, float4(suv, 0, 0)).rgb * w;
            wsum += w;
        }
    }
    // Thin things (a pipe, a pole, a truss 1 - 3 pixels wide, a car's edge from afar) often have none
    // of the four half-res texels on them: the least wrong one (the wall or road behind, lit or in
    // shadow) came through, a different one from pixel to pixel - a speckled strip along the arches'
    // pipes (my screen 211), a dotted ring around a distant car. Without a texel that matches them
    // they get less and less of this pass's darkening (the game's own shading and shadows stay):
    // softer, never speckled.
    // Only a pixel in front of all four (the pipe before the wall) goes without: one behind them (the
    // road beside the car, whose texels hold the car) keeps the weighted value - faded, it left a light
    // rim around the car's contact shadow and ambient occlusion (my screens 242, 243).
    float inFront = step(z, nearest * 0.97 - 0.05);
    return lerp(1.0, sum / max(wsum, 1e-6), max(smoothstep(0.05, 0.3, match), 1.0 - inFront));
}

// Rain on every surface, not only the road: thin streams running down steep wet surfaces
// (walls, barriers, the car's flanks) and small splash rings on everything that faces the
// sky (barrier tops, the car's roof). Puddles have their own ripples.
float3 rainOnSurfaces(float3 c, float3 world, float3 nWorld, float dist, float3 skyLight, float puddle) {
    float rain = saturate(u_Weather.y) * saturate(u_Weather.x * 1.5);
    if (rain <= 0.0 || dist > 40.0) return c;
    float t = u_Proj2.z;
    float fade = 1.0 - smoothstep(20.0, 40.0, dist);
    float steep = 1.0 - smoothstep(0.35, 0.7, abs(nWorld.y));
    if (steep > 0.0) {
        float3 tangent = normalize(cross(float3(0, 1, 0), nWorld) + 1e-5);
        float u = dot(world, tangent) * 6.0; // a stream every ~16 cm at most
        float col = floor(u);
        float h = hash12(float2(col, 3.7));
        float x = frac(u) - 0.5 - (h - 0.5) * 0.4 + sin(world.y * 7.0 + h * 6.0) * 0.08;
        float seg = frac(world.y * 1.5 + t * (0.8 + h) + h * 10.0);
        float stream = smoothstep(0.09, 0.0, abs(x)) * smoothstep(0.0, 0.1, seg) * smoothstep(0.75, 0.3, seg) * step(0.55, h);
        c = lerp(c, c * 0.6 + skyLight * 0.35, stream * steep * fade * rain);
    }
    float up = smoothstep(0.5, 0.8, nWorld.y) * (1.0 - puddle);
    if (up > 0.0) {
        float2 q = world.xz * 5.0; // 20 cm cells, one drop at a time each
        float2 cell = floor(q);
        float h = hash12(cell);
        float cycle = t * 2.5 * (0.5 + h) + h * 13.0;
        float phase = frac(cycle);
        float hit = step(1.0 - rain * 0.6, hash12(cell + floor(cycle) * 1.37));
        float2 centre = float2(hash12(cell + 1.3), hash12(cell + 2.9)) * 0.6 + 0.2;
        float d = length(frac(q) - centre);
        float ring = smoothstep(0.045, 0.0, abs(d - phase * 0.3)) * (1.0 - phase) * (1.0 - phase) * hit;
        c += skyLight * ring * up * fade * 0.35;
    }
    return c;
}

// Neon light from quarter res: only from texels at this pixel's depth (a plain bilinear
// upsample leaves 4x4 blocks along every edge, a chessboard around the car).
float3 upsampleSpill(float2 uv, float z) {
    float2 t = u_Screen.zw * 4.0;
    float3 sum = 0;
    float wsum = 0.0;
    [loop] for (int k = 0; k < 4; k++) {
        float2 o = float2(k == 1 || k == 3 ? 0.5 : -0.5, k >= 2 ? 0.5 : -0.5) * t; // no bit ops in ps_3_0
        float4 s = tex2Dlod(s9, float4(uv + o, 0, 0));
        float w = exp(-abs(s.a - z) / (0.06 * z + 0.15));
        sum += s.rgb * w;
        wsum += w;
    }
    return sum / max(wsum, 0.5);
}

float3 upsampleGI(float2 uv, float z, float3 n) { // from quarter res, depths from s3 (half res)
    float2 halfTexel = u_Screen.zw * 4.0;
    float2 base = (floor(uv / halfTexel - 0.5) + 0.5) * halfTexel;
    float3 sum = 0;
    float wsum = 0, match = 0, nearest = 1e9;
    [loop] for (int j = 0; j < 2; j++) {
        [loop] for (int i = 0; i < 2; i++) {
            float2 suv = base + float2(i, j) * halfTexel;
            float4 nd = tex2Dlod(s3, float4(suv, 0, 0));
            float2 f = 1.0 - abs(uv - suv) / halfTexel;
            float m = exp(-abs(nd.w - z) / (0.03 * z + 0.05)) * (pow(saturate(dot(nd.xyz, n)), 8.0) + 0.002);
            float w = max(f.x * f.y, 0.001) * m;
            match = max(match, m);
            nearest = min(nearest, nd.w);
            sum += tex2Dlod(s11, float4(suv, 0, 0)).rgb * w;
            wsum += w;
        }
    }
    // As upsampleOcclusion: no matching texel (a thin thing), no bounce light rather than the wrong one.
    return sum / max(wsum, 1e-6) * max(smoothstep(0.05, 0.3, match), 1.0 - step(z, nearest * 0.97 - 0.05));
}

// Light sources in the game's LDR image: lamps and neon strips. Returns 0..1.
//   c = linear colour, nWorld = world normal, rd = view ray (to tell sun glare from lights)
float emissiveAmount(float2 uv, float3 c, float3 nWorld, float3 rd, float dist, float z) {
    // Far away the game's mipmaps blend a strip with its dark frame: it gets dimmer, so
    // the bar for "bright" comes down with distance.
    float low = lerp(0.5, 0.28, saturate((dist - 20.0) / 150.0));
    float peak = max(c.r, max(c.g, c.b));
    if (peak <= low) return 0.0;
    float sat = (peak - min(c.r, min(c.g, c.b))) / max(peak, 1e-3);
    // Erode: single bright texels (specular glints on asphalt lit by floodlights) are
    // texture detail, not lights. A pixel survives if it continues along some axis, so
    // thin lines - the neon strips far down the track - stay lights.
    float along = 0.0;
    [loop] for (int e = 0; e < 4; e++) {
        float2 eo = (e == 0 ? float2(1, 0) : (e == 1 ? float2(0, 1) : (e == 2 ? float2(1, 1) : float2(1, -1)))) * u_Screen.zw;
        float3 ea = toLinear(tex2Dlod(s0, float4(uv + eo, 0, 0)).rgb);
        float3 eb = toLinear(tex2Dlod(s0, float4(uv - eo, 0, 0)).rgb);
        along = max(along, min(max(ea.r, max(ea.g, ea.b)), max(eb.r, max(eb.g, eb.b))));
    }
    peak = min(peak, along);
    // The mean of a ring of 8 samples around the pixel. Samples well in front of the pixel
    // (the car in front of a white barrier, a pole) are not its surroundings: they count as
    // bright as the pixel. Counted as dark they made a glowing echo of the car on the
    // barrier, which drove along with it like a ghost.
    float surround = 0.0;
    float2 r = float2(0.012 * u_Screen.y * u_Screen.z, 0.012);
    [loop] for (int k = 0; k < 8; k++) {
        float a = k * (PI / 4.0) + 0.39;
        float2 suv = uv + float2(cos(a), sin(a)) * r;
        float3 sc = toLinear(tex2Dlod(s0, float4(suv, 0, 0)).rgb);
        float front = tex2Dlod(s3, float4(suv, 0, 0)).w < z * 0.85 ? 1.0 : 0.0;
        surround += lerp(max(sc.r, max(sc.g, sc.b)), peak, front);
    }
    surround /= 8.0;
    // Clearly brighter than the surroundings (lamps at night) ...
    float contrast = saturate((peak - surround) * 3.0) * pow(smoothstep(0.75, 1.0, peak), 2.0);
    // The older games (u_Neon.z) on a day map: white is paint, not a lamp. The white letters of the ad banners and
    // the checkerboards stood out of their dark surroundings and glowed (Game HDR off, my screen 457). Only
    // coloured light counts there (tail lights, the start lamps), at half its strength; night maps as before.
    if (u_Neon.z > 0.5 && u_Light2.y > -0.5) contrast *= 0.5 * smoothstep(0.35, 0.7, sat);
    // ... or a strongly coloured bright strip (neon), which glows in daylight too. Not on the older games
    // (u_Neon.z): they have no neon strips, only blue banners and boards (neonStripAt).
    float neon = u_Neon.z > 0.5 ? 0.0 : smoothstep(0.5, 0.8, sat) * smoothstep(low, low + 0.35, peak);
    float amount = max(contrast, neon * 0.75);
    // The sun's glare is a reflection, not a light: white, and either on the road (facing
    // up) or on any surface that mirrors the sun towards the camera (roofs, glass).
    // Sunset glare is orange, so in the mirror direction only clearly saturated colour
    // (neon) stays a light.
    float white = 1.0 - smoothstep(0.3, 0.6, sat);
    float mirror = u_Light2.y > 0.5 ? smoothstep(0.75, 0.95, dot(reflect(rd, nWorld), u_SunWorld.xyz)) : 0.0;
    float glare = max(smoothstep(0.7, 0.9, nWorld.y) * white, mirror * (1.0 - smoothstep(0.6, 0.9, sat)));
    // On a night map nothing white is sun glare: lamps facing up stay lamps.
    if (u_Light2.y < -0.5) glare = 0.0;
    return amount * (1.0 - glare);
}

// The game bakes its sun into the image: lit sides, and white specular glare where a
// surface mirrors the sun. Day-for-night (a night sky over a day map) takes it back out.
//   Returns the factor for the colour.
//   around = the older games: the surface's brightness around the pixel (linear luma; luma(c) where unknown)
float removeGameSun(float3 c, float3 nWorld, float3 rd, float sat, float night, float around) {
    if (night <= 0.0 || u_Light2.y < 0.5) return 1.0;
    float3 sun = u_SunWorld.xyz;
    float above = saturate(sun.y * 6.0 + 0.4);
    // Direct light: the sun side was lit with about twice the ambient.
    float direct = saturate(dot(nWorld, sun)) * above;
    float k = 1.0 / (1.0 + direct * 1.1 * night);
    // Glare: bright, white and in the mirror direction of the sun.
    float mirror = pow(saturate(dot(reflect(rd, nWorld), sun)), 4.0) * above;
    // (Sunset glare is orange: only clearly coloured light - neon - is safe.)
    float glare = mirror * (1.0 - smoothstep(0.45, 0.8, sat)) * smoothstep(0.15, 0.5, luma(c));
    // Glare comes down to the level of plain lit asphalt - not below it, or it would leave
    // dark patches. Moonlight is flat: what's still bright gets compressed.
    float l = luma(c) * k;
    float cap = lerp(1.0, min(1.0, 0.11 / max(l, 1e-3)), saturate(glare * 2.0) * night);
    // The older games (u_Neon.z): flattened by the brightness around the pixel, not its own. Keyed to each pixel it
    // took the most off the concrete's bright parts and the least off its marks: the night road lost a fifth of its
    // contrast (my screen 456, previewer: relative contrast 0.235 without the night, 0.185 with it). One factor for a
    // patch of road keeps its texture; the patch gets about as dark as before.
    float lf = (u_Neon.z > 0.5 ? around * k : l) * cap;
    float flatten = 1.0 / (1.0 + 2.5 * night * lf);
    return k * cap * flatten;
}

// EngineLights: the neon strips (road borders) are plain block material to the game, a blue
// stripe in a grey texture: only their colour tells them. Bright, deeply saturated blue (in the
// game's float image above 1.0 near by); not the paler, darker blue of platform paint or banner
// letters, not floodlit grass (green), white or a car. Returns 0..1.
//   c = linear colour (unclamped), mat = the game's material (g: car, glass, grass; with the neon
//   strips known by their material, u_Neon.x, also above 0.1 on everything but those materials:
//   the colour then only picks the strip out of its material's texture)
float neonStrip(float3 c, float dist, float4 mat) {
    float peak = max(c.r, max(c.g, c.b));
    float3 cl = min(c, 1.0);
    float pl = min(peak, 1.0);
    float sat = (pl - min(cl.r, min(cl.g, cl.b))) / max(pl, 1e-3);
    float blue = (cl.b - max(cl.r, cl.g)) / max(pl, 1e-3);
    // Far away the mipmaps blend the strip with its frame: dimmer.
    float low = lerp(0.6, 0.35, saturate((dist - 20.0) / 150.0));
    return smoothstep(0.7, 0.9, sat) * smoothstep(0.25, 0.45, blue) * smoothstep(low, low + 0.4, peak) * (mat.g < 0.1 ? 1.0 : 0.0);
}

// The same without the saturation test, for PS_NeonGlow inside a wide band of a strip's blue (the
// curbs). The game's own sheen on the curb (its soft specular, strongest at the flat angle a few
// metres in front of the car) mixes white into the blue: saturation 0.6-0.8 instead of 0.9, right
// on the test's ramp, and the worn spots in the curb's texture fell below it and the clean paint
// above. The curb in front of the car glowed in patches and the rest of it was the darker night
// surface (my test, A01 at night, capture_127). Still blue first (the blue test) and bright.
float neonBand(float3 c, float dist, float4 mat) {
    float peak = max(c.r, max(c.g, c.b));
    float3 cl = min(c, 1.0);
    float pl = min(peak, 1.0);
    float blue = (cl.b - max(cl.r, cl.g)) / max(pl, 1e-3);
    float low = lerp(0.6, 0.35, saturate((dist - 20.0) / 150.0));
    return smoothstep(0.25, 0.45, blue) * smoothstep(low, low + 0.4, peak) * (mat.g < 0.1 ? 1.0 : 0.0);
}

// The older games (u_Neon.z): no neon by colour. Their stadium has no neon strips: in my ESWC captures (437-454)
// all bright, deeply saturated blue is ad banners and screens (Advertising\Ad8x1*), the start logo, flags and
// car skins, and with the presets that glow strips (Performance, Vibrant, Neon) every blue banner and ESWC board
// glowed (my screens 455/456, 2026-12-08). Before, a line test (a ring of 8 samples) kept the wide banners out,
// not the narrow boards. Only a material may say what glows (u_Neon.x), as on Forever; the 2006 engine's table
// has none, so there nothing glows as neon. Lamps still glow by their brightness (the contrast test).
float neonStripAt(float2 uv, float3 c, float dist, float4 mat) {
    [branch] if (u_Neon.z > 0.5 && u_Neon.x < 0.5) return 0.0;
    return neonStrip(c, dist, mat);
}

// GameLight: how much of a surface's light is the game's lamps, from the light the game's own
// shader lit it with (s15: its debug view's diffuse light, baked lightmap and prelight plus
// ambient; the car's sun and ambient), not from the image. In the image a white wall in the
// moonlight and dark asphalt under a lamp can be equally bright; their light is not. 1 is the
// paint as it is (the day sun's full light on the ground, which the game caps there): at night it
// should take stacked baked light (lamps over the dome and the moon) to get above it. A first
// guess: the first F12 with GameLight (.lit16, tools/gbuffer.py --light) shows the real levels.
// 0 where the light isn't the surface's (drawn by a shader without it, or covered later by one:
// its distance doesn't match the depth's).
//   dist = the surface's distance from the eye
float lampLight(float2 uv, float dist) {
    float4 g = tex2Dlod(s15, float4(uv, 0, 0));
    bool known = g.w > 0.0 && abs(g.w - dist) < 0.01 * dist + 0.03;
    return known ? smoothstep(1.0, 1.6, max(g.r, max(g.g, g.b))) : 0.0;
}

// engine (PS_LightingEngine, EngineLights): the light sources are what the game drew as light
// (lamp materials, its additive glows), nothing is guessed from the image. Its own entry point:
// without the guess it has room, and PS_Lighting stays exactly as it was.
// gameLight (PS_LightingGameLight, GameLight): engine, and the night spares what the game's lamps
// light, by the game's own light (s15).
// The lighting in two passes (my split of 2026-11-27: the one pass was at 3900 instruction slots
// and out of temp registers, no room left for a fix). Pass A (PS_LightSurface*) shades the surface
// up to the reflections and writes what the rest needs into four float targets (MRT); pass B
// (PS_Lighting*) adds the reflections, the haze, the night and the lights. Each part as it was:
// the image is the same but for the float targets' rounding.
//   o0 = colour (linear, before the reflections), wet    o1 = waves' slope xy, water, puddle
//   o2 = glow (the lights' own, added at the end), dry   o3 = bounce light (GI), sun visibility
// Sky pixels: o0 = the finished sky.
// How much of the game's added light is a lamp's bright core (the glare spreads that part, the
// lighting takes it out): the bulbs, not their dim cones and pools on the road.
float lampCore(float3 added) {
    return smoothstep(0.35, 1.0, max(added.r, max(added.g, added.b)));
}

struct SurfaceOut {
    float4 o0 : COLOR0;
    float4 o1 : COLOR1;
    float4 o2 : COLOR2;
    float4 o3 : COLOR3;
};

SurfaceOut surfaceOut(float4 a, float4 b, float4 c, float4 d) {
    SurfaceOut o;
    o.o0 = a;
    o.o1 = b;
    o.o2 = c;
    o.o3 = d;
    return o;
}

SurfaceOut lightingSurface(float2 uv, float2 vpos, uniform bool engine, uniform bool gameLight) {
    // s0: with GameHdr the game's float image: the colour keeps the light its 8-bit target cut
    // (a floodlit ramp, the car body: texture instead of flat white). The lamp guess and the
    // glow work on the 0..1 range they were tuned on.
    float3 cGame = tex2Dlod(s0, float4(uv, 0, 0)).rgb;
    float3 c = toLinear(cGame);
    // EngineLights: what the game's additive draws added (glows, the lamps' halos) is light, not
    // surface: taken out here (no AO, haze or night darkening on it) and added back as light below.
    // The game adds in its own (display) values: the surface is what's left there.
    float3 added = 0;
    if (engine && u_Engine.x > 0.5) {
        float3 surface = toLinear(max(cGame - tex2Dlod(s14, float4(uv, 0, 0)).rgb, 0.0));
        added = max(c - surface, 0.0);
        c = surface;
    }
    float3 albedo = c;
    float4 nd = tex2Dlod(s1, float4(uv, 0, 0));
    float3 rdView = normalize(viewPosition(uv, 1.0));
    float3 rd = viewToWorldDir(rdView);
    float daylight = u_SunWorld.w;
    float4 skyAvg = tex2Dlod(s4, float4(0.5, 0.5, 0, 0));
    // Shared by the sky and the ground below, computed once: every call is inlined, and two
    // copies pushed this shader over the 4096 instruction slots many D3D9 drivers allow.
    float sceneDist = nd.w >= SKY_Z ? SKY_Z : length(viewPosition(uv, nd.w));
    float streaks = u_Weather.y > 0.0 ? rainStreaks(rd, sceneDist) : 0.0;
    float veil = u_Snow.x > 0.0 ? snowVeil(rd, sceneDist) : 0.0;
    float4 volume = volumetricLight(uv, rd, daylight);

    if (nd.w >= SKY_Z) return surfaceOut(0, 0, 0, 0); // the sky: pass B

    float3 n = nd.xyz;
    float3 p = viewPosition(uv, nd.w);
    float3 occ = upsampleOcclusion(uv, nd.w, n);
    float dist = sceneDist; // the same length, once (instruction slots)

    // Low-frequency normal for relighting: averages neighbours on the same surface so
    // reconstruction noise (z-fighting decals, mesh seams) doesn't flicker the sun term.
    float3 nLight = n;
    float2 o = u_Screen.zw * 3.0;
    [loop] for (int k = 0; k < 4; k++) {
        float2 dir = k == 0 ? float2(1, 1) : (k == 1 ? float2(-1, 1) : (k == 2 ? float2(1, -1) : float2(-1, -1)));
        float4 s4 = tex2Dlod(s3, float4(uv + dir * o, 0, 0));
        nLight += s4.xyz * (abs(s4.w - nd.w) < 0.02 * nd.w ? 1.0 : 0.0);
    }
    nLight = normalize(nLight);
    float3 nWorld = viewToWorldDir(nLight);
    float3 world = worldPosition(p);
    float flatness = smoothstep(0.8, 0.97, nWorld.y);

    // Expand the LDR image back toward HDR: light sources glow.
    float emissive = engine ? 0.0 : emissiveAmount(uv, min(c, 1.0), nWorld, rd, dist, nd.w);
    // The game's materials (in game; the previewer has none): r lamp, g car / glass / grass,
    // b water, a light the game added on top. Added light (headlight pools, glows over a
    // surface) keeps the game's brightness but is no light source of its own: it was boosted
    // to flat white. Lamps keep their guess.
    float4 mat = u_Mat.x > 0.5 ? tex2Dlod(s13, float4(uv, 0, 0)) : float4(0, 0, 0, 0);
    // ShadowFilter New: grass (g 64/255) is lit with the ground's normal. The detail grass's blades and the
    // depth's steps far away gave every pixel its own N.L, a salt-and-pepper sun term (capture 356).
    if (u_ShadowFilter.x > 0.5 && abs(mat.g - 0.251) < 0.03) {
        nWorld = float3(0, 1, 0);
        nLight = worldToViewDir(nWorld);
    }
    // Clean highlights: a car is no lamp. At night its bright body (white, facing up) passed for
    // one and glowed x HighlightBoost: a washed-out, pink-white car. Its lights have the game's
    // own glow sprites.
    // GameHdr: what the engine draws as a light (self-illuminated materials, the cars' lights)
    // glows whatever the guess says. In the game's float image a lamp is no brighter than
    // floodlit concrete (both about 1.0..1.5): the longer shoulder turned missed lamps grey.
    float peakC = max(c.r, max(c.g, c.b));
    emissive = max(emissive * saturate(6.0 - mat.g * u_Clean.x), // car (g 1) 0; glass (.5), grass, off: 1
                   mat.r * saturate(peakC * u_Clean.z + u_Clean.w)); // its bright parts (0.4..0.8); no GameHdr: 0
    // EngineLights: the neon strips glow as the guess let them (its neon branch, x 0.75), by their
    // own strength (u_Engine.w, Neon strips glow). No reflection, wet sheen or grass on them.
    float3 glow = min(c, 1.0) * u_Rays.w * emissive;
    if (engine) {
        float neon = neonStripAt(uv, c, dist, mat) * 0.75;
        glow = min(c, 1.0) * u_Rays.w * max(emissive, neon * u_Engine.w);
        emissive = max(emissive, neon);
    }
    // White lights and screens glow less than coloured ones, or they bleach to flat white.
    float sat = (peakC - min(c.r, min(c.g, c.b))) / max(peakC, 1e-3);
    glow *= lerp(0.6, 1.0, smoothstep(0.25, 0.6, sat));

    // The game bakes a bright sun glare into the asphalt; tame it so the road doesn't
    // wash out to white (it's a reflection, it gets its sun highlight further down).
    // Below the tonemapper's knee the asphalt keeps its texture contrast.
    // Clean highlights (EngineLights): how bright the surface is around the pixel, not the pixel
    // itself. Keyed to each pixel, the tame took the most off the bright concrete and the least
    // off its darker stains and tyre marks: the game's road texture came out flat grey (a third
    // of its contrast, capture_105). The average of eight taps on a ring (2.2 % of the screen's
    // height, 32 px at 1440p), those within 35 % of the pixel's brightness only: a dark seam, a
    // tyre or a barrier next to the road leaves no lighter halo on it. The road's average stays
    // as dark as before. Only in the EngineLights entry points (PS_Lighting has no slots left
    // and is as it was); CleanHighlights off is the old look. The weights ramp down from 15 to 50 %:
    // hard ones (in or out) flipped from pixel to pixel on a textured wall or stand, the average with
    // them and the tame with the average - a checkered dither over the stands and walls far away (my
    // screens 215, 217, 235; the tame halves its strength over two steps of its ramp).
    float glare = 0.0;
    float flatAround = luma(c); // the older games' night flattening (removeGameSun): the plane's brightness around
    if (engine) {
        float around = luma(c);
        [branch] if (u_Clean.x > 0.5) {
            float centre = luma(cGame);
            float2 sum = float2(centre, 1.0);
            float2 wide = sum; // the older games: every tap on the plane, whatever its brightness
            float2 step = float2(u_Screen.y * u_Screen.z, 1.0) * 0.022; // a circle on screen
            float2 dir = float2(0.92387953, 0.38268343); // 22.5 degrees, turned by 45 each tap
            // The older games (u_Neon.z, the 2006 engine): only taps on the pixel's own surface. A pillar, pole
            // or car in front of the road is no part of "around": counted by brightness alone, a darker pillar
            // 30 % under the concrete still weighed in by half, the average round it came out darker, the tame
            // weaker, and the road kept a lighter halo 30 px wide on both sides of the pillar, up the wall behind
            // it too (my ESWC captures 434/435: up to +13 of 255 beside the pillar, flat in the game). Forever
            // and TrackMania 2 keep the loop as it was (2.1.0's look, unchanged to the bit).
            [branch] if (u_Neon.z > 0.5) {
                [loop] for (int k = 0; k < 8; k++) {
                    float2 tuv = uv + dir * step;
                    float t = luma(tex2Dlod(s0, float4(tuv, 0, 0)).rgb);
                    // The depth the pixel's plane would have there, against the depth there (within 3-6 %). A
                    // height above the plane let the pillar through: seen from 2-3 m up, its side next to the
                    // road 25 m nearer is only 1-2 m above it.
                    float3 tr = viewPosition(tuv, 1.0);
                    float tz = tex2Dlod(s1, float4(tuv, 0, 0)).w;
                    float pz = dot(p, nLight) / min(dot(tr, nLight), -1e-4); // behind or edge-on: far off, out
                    float onPlane = saturate(2.0 - abs(tz - pz) / (0.03 * tz));
                    sum += float2(t, 1.0) * saturate((centre * 0.5 - abs(t - centre)) / (centre * 0.35 + 1e-4)) * onPlane;
                    wide += float2(t, 1.0) * onPlane;
                    dir = float2(dir.x - dir.y, dir.x + dir.y) * 0.70710678;
                }
                flatAround = toLinear(wide.x / wide.y).x * (luma(c) / max(toLinear(centre).x, 1e-4));
            } else {
                [loop] for (int k = 0; k < 8; k++) {
                    float t = luma(tex2Dlod(s0, float4(uv + dir * step, 0, 0)).rgb);
                    sum += float2(t, 1.0) * saturate((centre * 0.5 - abs(t - centre)) / (centre * 0.35 + 1e-4));
                    dir = float2(dir.x - dir.y, dir.x + dir.y) * 0.70710678;
                }
            }
            around = toLinear(sum.x / sum.y).x; // grey: its luma
        }
        // Nor on a car (the game's material g 1; glass .5 and the rest as before): its paint is no
        // asphalt with a baked sun, and its normals, rebuilt from the depth, tilt from pixel to pixel
        // along every panel and crease. Each tilted pixel kept its brightness between darkened ones:
        // thin white lines and 2-4 px blocks over the Stadium car's nose, pods and wing (my screen
        // 185). Only here: PS_Lighting (EngineLights off) is at its slot limit.
        glare = smoothstep(0.6, 0.9, nWorld.y) * (1.0 - emissive) * smoothstep(0.18, 0.55, around) * (1.0 - smoothstep(0.25, 0.5, sat)) *
                (1.0 - saturate(mat.g * 2.0 - 1.0));
    } else {
        // The older games (u_Neon.z): none. Keyed to each pixel the damping took the most off the bright concrete and
        // the least off its stains and tyre marks, and the sunlit road came out flat (Game HDR off, my screen 457:
        // previewer relative contrast 0.045, the game's 0.087; without it 0.10). With Game HDR the ring average
        // above keeps the contrast; here there is no slot left for it.
        glare = u_Neon.z > 0.5 ? 0.0 : smoothstep(0.6, 0.9, nWorld.y) * (1.0 - emissive) * smoothstep(0.18, 0.55, luma(c)) * (1.0 - smoothstep(0.25, 0.5, sat));
    }
    // Clean highlights: only where the game baked a sun. Night maps (and day maps lit at
    // midnight) have none: floodlit white got x0.6 wherever the lamp guess said "no lamp" and
    // stayed where it said "lamp", so the same white of the game became a patchwork (frost on
    // the start ramp).
    if (u_Clean.x > 0.5 && u_Light2.y < -0.5) glare = 0.0;
    c *= lerp(1.0, 0.6, glare);
    c *= removeGameSun(c, nWorld, rd, sat, u_Sky.y, flatAround);

    // --- Grass ---
    float grass = grassMask(c, nWorld, emissive);
    // The game's grass material (g .25): no mirror, gloss, puddle or water on it, whatever its
    // colour. The colour guess above loses the grass in a low sun (orange light: A01 at sunset,
    // capture_112, 98 % of the lawn under half) and the dry track's reflection turned the lawn
    // into a lake mirroring the supports. Only the reflections take it: the grass's look
    // (detail, back light, wet sheen) keeps the guess as before.
    // The game's dirt (g .30, its Soil shaders) counts too: no mirror and no water on it. In
    // shadow its colour no longer read as dirt (below) and the dry track's reflection made a
    // dirt platform a mirror of the walls (capture_133). Only puddles tell them apart.
    float grassMat = abs(mat.g - 0.25) < 0.1 ? 1.0 : 0.0;
    if (u_Nature.x + u_Nature.y > 0.0 && grass > 0.0) c = grassDetail(c, world, rd, dist, grass);

    // --- Wet surfaces, puddles, water ---
    float wet = u_Weather.x * (1.0 - grass * 0.5) * (1.0 - emissive);
    // Puddles form on dirt (g .30), not on grass (.25).
    float puddle = puddleMask(world, flatness, engine ? max(grass, mat.g < 0.275 ? grassMat : 0.0) : grass) * (1.0 - emissive);
    float water = waterMask(c, nWorld, world, nd.w, emissive);
    // The game's own water material (the TMUF sea, which reports no height): water wherever
    // it is flat, at any distance.
    // With its height known the material's water is flat by definition: the plane, not the normal
    // rebuilt from the depth (far out it tilts with the depth's steps, row by row: streaks). Beyond
    // 600 m the material alone: the depth there can't tell the plane, and the z-fight snap pulls
    // whole runs of pixels beside an island off it (dark fans across the sea). Not in the GameLight
    // entry point (its temp registers).
    float offPlane = min(abs(world.y - u_Water.x), abs(world.y - u_Water.y));
    float depthStep = gameLight ? 0.0 : depthStepHeight(uv, nd.w);
    water = max(water, mat.b * (!gameLight && u_Water.z > 0.5 ? max(step(offPlane, 1.0 + depthStep * 2.0), step(600.0, nd.w)) : smoothstep(0.9, 0.98, nWorld.y)) * u_Weather.w);
    // Grass at the water's height (Island shores, the Stadium lawn 1 m above its water blocks)
    // is no water. Puddles and this only in the EngineLights entry points: PS_Lighting has
    // no slots left (3900).
    if (engine) water *= 1.0 - grassMat;
    // Stadium water blocks (u_Water.z 2-3): only their height is known (8 m), and dirt lies
    // there too. Once the map's water was seen as the water material, only on it; before,
    // no dark brown (dirt).
    if (u_Water.z > 2.5) water = min(water, mat.b);
    else if (u_Water.z > 1.5) water *= 1.0 - smoothstep(1.05, 1.2, albedo.r / max(albedo.b, 1e-4)) * (1.0 - smoothstep(0.06, 0.15, luma(albedo)));
    // The open sea far out (other materials than near the shore): whatever lies at its level.
    // Computed once for here and the night sky's sea below (saves instruction slots).
    float seaFar = u_Water.z > 0.5 && u_Water.z < 1.5 ? step(abs(world.y - u_Water.x), 1.0 + nd.w * 0.003) : 0.0;
    if (nd.w > 400.0) water = max(water, seaFar * u_Weather.w);
    water *= waterNear(dist);
    // --- Snow on the ground (dry, matte: no wet sheen or puddles under it) ---
    float3 snowColour;
    float snow = snowCover(c, world, nWorld, dist, grass, emissive, water, snowColour);
    if (snow > 0.0) snow *= 1.0 - max(carBody(world), smallObject(world, dist)); // cars keep their paint
    if (snow > 0.0) {
        c = lerp(c, snowColour, snow);
        albedo = lerp(albedo, snowColour, snow);
        wet *= 1.0 - snow;
        puddle *= 1.0 - snow;
    }
    // The 2006 engine's ground materials (u_Neon.y: grass, dirt, sand, snow, rock by their textures): no wet
    // sheen on them either (the dry reflection goes below, grassMat, as on Forever; puddles stay off the grass
    // class, which these games' ground all is). Their dirt roads (LegacyWetDirtRoads) are Forever's dirt
    // (g .30): no dry mirror, but wet and puddles as on any road. Not in the GameLight entry point: at its
    // temp register limit, and those games have no game light (GameLight is Forever's).
    if (!gameLight) wet *= 1.0 - (mat.g < 0.275 ? grassMat : 0.0) * u_Neon.y;
    float reflectivity = max(max(wet * lerp(0.12, 0.55, flatness), puddle), water);
    // Dry reflections: 0..1 a glossy sheen, 1..2 polished like a showroom floor (objects and
    // checkpoints mirror clearly in the dry track).
    float polish = saturate(u_Nature.w - 1.0);
    float dry = flatness * (1.0 - grass) * (1.0 - emissive) * (1.0 - snow);
    // Dirt (warm brown, rough) mirrored the banners like a polished floor: a faint sheen only.
    float dirt = smoothstep(0.3, 0.45, sat) * (1.0 - smoothstep(0.75, 0.9, sat)) * saturate((c.r - c.g) / max(c.r, 1e-3) * 8.0) *
                 saturate((c.g - c.b) / max(c.r, 1e-3) * 8.0);
    // Clean water (u_Water2.x): the game's water is no dry track either. It took the dry track's
    // reflection blur (ReflectionBlur, a disc of 8 taps) and polish: what it mirrored came out
    // soft and grainy.
    dry *= saturate(1.0 - 0.85 * dirt - water * u_Water2.x) * (1.0 - grassMat);
    // WaterLook Calm (u_Wave.z 3): the game's water keeps its own mirror, none of the dry track's on it.
    if (u_Wave.z > 2.5) dry *= 1.0 - mat.b;
    reflectivity = max(reflectivity, min(u_Nature.w, 1.0) * dry * lerp(0.35, 1.0, polish));
    polish *= dry;
    float2 slope = 0;
    if (reflectivity > 0.0) {
        float t = u_Proj2.z;
        // On the game's water the waves sit on the exact plane: the depth's steps would shear
        // them row by row.
        float2 xz = world.xz;
        if (water > 0.0 && u_Water.z > 0.5) {
            float waterY;
            waterLevelMatch(world, waterY);
            xz = waterSurface(rd, waterY, world).xz;
        }
        if (u_Weather.y > 0.0) slope = rippleSlope(xz, t) * u_Weather.y * (puddle + water + wet * 0.25);
        if (water > 0.0) slope += waveSlope(xz, t, rd, dist) * water;
        // Rough wet asphalt breaks the reflection up.
        if (wet > 0.0) {
            float2 q = world.xz * 6.0;
            slope += (float2(noise2(q), noise2(q + 9.7)) - 0.5) * 0.12 * wet * (1.0 - puddle);
        }
    }
    // Water is flat: the normal from the depth steps row by row far out (striped mirror images).
    // Clean water: the mirrored direction (sky, Fresnel, glint) takes a quarter of the waves'
    // slope; the full slope still moves the mirror image and the pool floor on screen. Seen at a
    // flat angle (a camera 24 m up, the water 100-160 m away: 14 px per wave) the full slope
    // swung the mirrored sky between the bright horizon and the darker sky above and the Fresnel
    // term with it: the regular wave field came out as a checker of bright and dark dashes.
    float3 nRefl = normalize(lerp(nWorld, float3(0.0, 1.0, 0.0), saturate(water * 2.0)) + float3(-slope.x, 0.0, -slope.y) * (1.0 - water * u_Water2.x * 0.75));
    // Refraction: the pool floor seen through moving waves, a little bluer with depth. Not with
    // WaterClarity (u_Wave.z): its pass did both, the floor moved twice and turned bluer twice.
    if (water > 0.0 && u_Wave.z < 0.5) {
        float2 refr = worldToViewDir(float3(slope.x, 0.0, slope.y)).xy * float2(1, -1) * 0.03;
        float3 below = toLinear(tex2Dlod(s0, float4(uv + refr, 0, 0)).rgb) * (luma(c) / max(luma(albedo), 1e-3));
        c = lerp(c, below * float3(0.82, 0.95, 1.0), water * 0.85);
    }
    // Water fills the pores: wet asphalt and puddles are darker.
    c *= lerp(1.0, 0.62, wet * lerp(0.4, 1.0, flatness)) * lerp(1.0, 0.6, puddle) * lerp(1.0, 0.55, water);
    // A night sky replaces the game's: the sunset its sea mirrors goes with it (GameSkyClouds keeps it).
    if (u_Mat.z > 0.5) {
        // Far out the sea is drawn by other materials: whatever lies at the sea level.
        float sea = mat.b;
        sea = max(sea, seaFar * saturate(nd.w / 200.0 - 1.0));
        // The sunset painted on a ring around the map (TMUF Island), far islands: no sunset at night.
        sea = max(sea, smoothstep(1000.0, 1600.0, nd.w));
        c = lerp(c, luma(c) * float3(0.7, 0.85, 1.0), sea * 0.85);
    }

    // --- Sun and sky light ---
    float ao = lerp(1.0, occ.r, u_Light.x);
    // The car (the game's material g 1, PS_LightingEngine only: the others are at their limits): the shadows of the maps
    // (casters, long shadows; b), not the screen-space trace. Traced at half resolution from normals
    // rebuilt from the depth, the car's curved panels shaded themselves in stripes one half-res
    // column wide under a low sun (A01 at sunset; my screen 185, the rear fenders). What the maps
    // hold (a bridge, the stands) still shades it.
    float sunVis = engine && !gameLight ? lerp(occ.g, occ.b, saturate(mat.g * 2.0 - 1.0)) : occ.g;
    float shadow = 1.0;
    // The sky's colour at the brightness of white (shadows and ambient occlusion take it on).
    const float3 skyTint = u_SkyColor.rgb / max(luma(u_SkyColor.rgb), 1e-3);
    if (u_SunView.w > 0.5) {
        float ndlRaw = dot(nLight, u_SunView.xyz);
        float ndl = saturate(ndlRaw);
        // The shadow's strength by N.L over a gentle ramp (-0.1 to 0.3), none on what faces away from the
        // sun (the game has darkened that side already; half of it there shaded the twisted columns' far
        // sides facet by facet, my screen 244). It took N.L x 4 before: under a low sun (5 degrees at sunset)
        // ground, roofs and stands sit at N.L 0.05 - 0.15, and the normal rebuilt from the depth wavers
        // by as much far away, so every shadow there came out in a checker and streaks of stronger and
        // weaker pixels (my screens 215, 225, 235, 236; with the caster maps, in game and in the previewer's
        // --casters splat).
        // Floors keep the old strength, by the sun's height alone (a low sun gave flat ground a third of
        // the shadow; the same for every pixel of it, so no checker).
        float floorUp = smoothstep(0.75, 0.92, nWorld.y);
        // Faces the sun only grazes (N.L under 0.15) take little of it: the game has them nearly unlit
        // already, and there the maps' texels stretch over metres of the face (a wall at 6 degrees to the
        // light: one texel of the whole-track map covers 10 m of it), so their shadow was noise (capture 338).
        // ShadowFilter New: the strength is in sunVis already (PS_OcclusionShadow, before its blur).
        shadow = lerp(1.0, sunVis, u_Light.z * (u_ShadowFilter.x > 0.5 ? 1.0 : lerp(smoothstep(-0.1, 0.3, ndlRaw), saturate(u_SunWorld.y * 4.0), floorUp)));
        // In shadow: lose direct light and take on the sky's colour.
        float shadowed = (1.0 - shadow);
        c *= lerp(1.0, 0.32, shadowed);
        c *= lerp(float3(1, 1, 1), skyTint, u_SkyColor.w * saturate(shadowed + (1.0 - ndl) * 0.35));
        // In sunlight: warm directional light.
        float lit = ndl * shadow * daylight;
        float3 sunTint = u_SunColor.rgb / max(luma(u_SunColor.rgb), 1e-3);
        c *= lerp(float3(1, 1, 1), sunTint * 1.15, u_SunColor.w * lit);
        // Grass is translucent: back-lit blades glow.
        if (grass > 0.0) c += c * sunTint * pow(saturate(dot(rd, u_SunWorld.xyz)), 4.0) * grass * lit * 0.6;
        if (snow > 0.0) c += snowSparkle(world, rd, dist, lit * u_SunColor.w) * snow;
    }
    c *= ao;
    // Ambient occlusion also tints toward the sky colour (bounce from the sky dome).
    c *= lerp(skyTint, float3(1, 1, 1), lerp(1.0, ao, 0.5 * u_SkyColor.w));

    // Neon light spilling onto nearby surfaces (screen-space, blurred light buffer).
    if (u_Light2.x > 0.0) {
        float3 spill = upsampleSpill(uv, nd.w);
        // Far away the glow would shrink to nothing: it gets stronger with distance (at night).
        // By day a neon strip lights sunlit concrete hardly at all: the spill on the road beside the kerbs
        // was a bluish-white band 40-60 px wide along both kerbs of every curve, doubled far away and
        // full on the bright road, that slid over the road with the view like a reflection (my captures
        // 288, 348, 349; NeonLight 0 took it off). By day a quarter of it, no distance boost.
        float dayCut = saturate(daylight);
        c += spill * u_Light2.x * 4.0 * lerp(1.0, 2.0, saturate(dist / 120.0) * (1.0 - dayCut)) * lerp(1.0, 0.25, dayCut) *
             lerp(0.15, 1.0, saturate(luma(c) * 5.0)) * ao * (1.0 - emissive);
    }

    // One bounce of light (added in pass B, after the reflections): the surface's own colour (the
    // game's image is the best albedo there is) times the light bounced onto it, less where it's
    // occluded. The game's image is already shaded (darker than the true albedo), hence the boost.
    float3 bounce = u_Volume.z > 0.0 ? albedo * upsampleGI(uv, nd.w, n) * u_Volume.z * 2.5 * lerp(0.5, 1.0, occ.r) : 0.0;
    // A booster pad (the game's material a .5, or .75 with added light on top; added light alone is 1):
    // the game draws it glowing whatever lies on the road. It keeps that colour: no shadow, AO, relighting,
    // gloss or water here, and pass B leaves the night's darkening off it (shadow -1 tells it). It took the
    // road's shading before: the floodlight mast's shadow over a glowing pad (my captures 392/393).
    [branch] if (abs(mat.a - 0.625) < 0.2) {
        c = albedo;
        wet = 0.0;
        slope = 0.0;
        water = 0.0;
        puddle = 0.0;
        dry = 0.0;
        bounce = 0.0;
        shadow = -1.0;
    }
    return surfaceOut(float4(c, wet), float4(slope, water, puddle), float4(glow, dry), float4(bounce, shadow));
}

// Pass B: s2/s9/s11/s13 = pass A's o0..o3 (point sampled), the rest as for pass A. The sky is drawn
// here (pass A leaves it).
float4 lighting(float2 uv, float2 vpos, uniform bool engine, uniform bool gameLight) {
    float4 nd = tex2Dlod(s1, float4(uv, 0, 0));
    // As in pass A.
    float3 cGame = tex2Dlod(s0, float4(uv, 0, 0)).rgb;
    float3 c = toLinear(cGame);
    float3 added = 0;
    if (engine && u_Engine.x > 0.5) {
        float3 surface = toLinear(max(cGame - tex2Dlod(s14, float4(uv, 0, 0)).rgb, 0.0));
        added = max(c - surface, 0.0);
        c = surface;
    }
    float3 rdView = normalize(viewPosition(uv, 1.0));
    float3 rd = viewToWorldDir(rdView);
    float daylight = u_SunWorld.w;
    float4 skyAvg = tex2Dlod(s4, float4(0.5, 0.5, 0, 0));
    float sceneDist = nd.w >= SKY_Z ? SKY_Z : length(viewPosition(uv, nd.w));
    float streaks = u_Weather.y > 0.0 ? rainStreaks(rd, sceneDist) : 0.0;
    float veil = u_Snow.x > 0.0 ? snowVeil(rd, sceneDist) : 0.0;
    float4 volume = volumetricLight(uv, rd, daylight);
    if (nd.w >= SKY_Z) {
        if (u_Sky.x > 0.5) {
            c = tex2Dlod(s5, float4(uv, 0, 0)).rgb; // with the game's foliage over its sky kept (skyCoverage)
        } else {
            // Game sky: richer gradient, glow around the sun.
            float horizon = 1.0 - saturate(rd.y * 3.0);
            float3 graded = lerp(c, c * c / max(luma(c), 1e-3), 0.35); // deepen saturation
            graded *= 1.0 + horizon * 0.25;
            c = lerp(c, graded, u_Atmo.w);
            if (u_SunView.w > 0.5) {
                float mu = dot(rd, u_SunWorld.xyz);
                c += sunScatter(rd, u_Rays.z * 0.5) * daylight;
                // The sun as on the clear sky: a soft core that blooms and a wider glow, no disc with an
                // edge (the game's own sun flare is hidden). All of it follows Sun glow (0 in storms).
                float sunMu = saturate(mu);
                c += u_SunColor.rgb * (pow(sunMu, 1500.0) * 16.0 + pow(sunMu, 250.0) * 2.5) * u_Rays.z * daylight;
            }
        }
        // Day-for-night on the game's own sky (storm, manual night setting).
        if (u_Sky.x < 0.5) c = lerp(c, luma(c) * float3(0.85, 0.9, 1.0), saturate(u_Sky.y * 1.6)) * lerp(1.0, 0.3, u_Sky.y);
        // Under a night sky the haze lies over the horizon too (nightHaze). Not in the GameLight entry
        // point (its temp registers).
        if (!gameLight && u_Sky.y > 0.0) {
            float4 haze = nightHaze(rd, daylight, skyAvg);
            // The band along the horizon brighter than the haze above it (on the sky only: mirrored in
            // the sea at a grazing angle it made a thin bright strip, my screen 234).
            c = lerp(c, haze.rgb, haze.a);
        }
        if (u_Clouds.x > 0.0) {
            float4 cloud = tex2Dlod(s6, float4(uv, 0, 0));
            // Lightning lights the cloud layer from inside.
            float3 inner = float3(0.75, 0.8, 1.0) * u_Light2.z * (1.0 - cloud.a) * 1.4;
            c = c * lerp(1.0, cloud.a, u_Clouds.x) + (cloud.rgb * lerp(1.0, 0.45, u_Sky.y) + inner) * u_Clouds.x;
        }
        c += float3(0.6, 0.65, 0.85) * u_Light2.z * 0.3 * saturate(rd.y * 3.0 + 0.3);
        // Not in the GameLight entry point: there it ran out of temp registers (the bolt's noise on
        // top of the sky branch) once the waves became texture reads.
        if (!gameLight) c += lightningBolt(rd);
        if (u_SunView.w > 0.5) c += volume.rgb;
        if (u_Weather.y > 0.0) c += (skyAvg.rgb * 0.8 + 0.03) * streaks;
        if (u_Snow.x > 0.0) {
            c = lerp(c, snowHaze(skyAvg.rgb), saturate(u_Snow.x * 0.35) * (1.0 - saturate(rd.y * 1.5)));
            c = lerp(c, snowHaze(skyAvg.rgb), veil * 0.7);
        }
        // LampSkyHalos: a lamp's halo reaches past what the lamp sits on, over the sky; the sky
        // above replaced it and cut the halo at the silhouette (a hard edge along the arch).
        // As on the surfaces below: Floodlights, and Lamp glare takes the bright cores only.
        // Over the game's own sky always (it drew its glows there, the sun's too): taken out here and
        // not put back, the floodlights' glow ended at the panels' outline in stepped boxes (my screen 254).
        [branch] if (engine && (u_Water2.z > 0.0 || u_Sky.x < 0.5)) {
            float glareTaken = u_Water2.w > 0.0 ? 1.0 - (1.0 - u_Water2.y) / u_Water2.w : 0.0;
            c += added * (1.0 + u_Rays.w * u_Engine.y) * u_Water2.w * (1.0 - glareTaken * lampCore(added));
        }
        return float4(c, 1);
    }
    float4 l0 = tex2Dlod(s2, float4(uv, 0, 0));
    float4 l1 = tex2Dlod(s9, float4(uv, 0, 0));
    float4 l2 = tex2Dlod(s11, float4(uv, 0, 0));
    float4 l3 = tex2Dlod(s13, float4(uv, 0, 0));
    float3 nLight = nd.xyz;
    float2 o = u_Screen.zw * 3.0;
    [loop] for (int k = 0; k < 4; k++) {
        float2 dir = k == 0 ? float2(1, 1) : (k == 1 ? float2(-1, 1) : (k == 2 ? float2(1, -1) : float2(-1, -1)));
        float4 s4 = tex2Dlod(s3, float4(uv + dir * o, 0, 0));
        nLight += s4.xyz * (abs(s4.w - nd.w) < 0.02 * nd.w ? 1.0 : 0.0);
    }
    nLight = normalize(nLight);
    float3 nWorld = viewToWorldDir(nLight);
    float3 world = worldPosition(viewPosition(uv, nd.w));
    float flatness = smoothstep(0.8, 0.97, nWorld.y);
    float dist = sceneDist;
    c = l0.rgb;
    float wet = l0.a;
    float2 slope = l1.xy;
    float water = l1.z, puddle = l1.w;
    float3 glow = l2.rgb;
    float dry = l2.a;
    float shadow = saturate(l3.a);
    float selfLit = l3.a < -0.5 ? 1.0 : 0.0; // a booster pad (pass A): no night darkening
    float polish = saturate(u_Nature.w - 1.0);
    float reflectivity = max(max(wet * lerp(0.12, 0.55, flatness), puddle), water);
    // A dry road by day is a soft sheen, not a mirror: at most half (the preset's Reflections 0.6 made
    // every sign a sharp mirror image in the asphalt, my screens 219, 222, 238/239). Polished (1..2)
    // stays the showroom floor it asks for.
    float dryOnly = dry * (1.0 - max(max(wet, puddle), water)) * (1.0 - polish);
    // Below Reflections 1 (the day presets' 0.6) a dry road keeps a quarter, not a half: the faint gloss
    // of the road blocks still showed (my test after the sheen change). From 1 on, half as before.
    float dryCut = dryOnly * (u_Nature.w < 1.0 ? 0.75 : 0.5);
    reflectivity = max(reflectivity, min(u_Nature.w, 1.0) * dry * lerp(0.35, 1.0, polish) * (1.0 - dryCut));
    polish *= dry;
    // The water's mirrored sky takes three quarters of the waves' slope (a quarter before, and a
    // floor of 0.4 to the reflection: seen flat the water became one grey mirror sheet without waves,
    // depth or shallows, my screens 224/230). The waves are irregular now (no checker to hide).
    float3 nRefl = normalize(lerp(nWorld, float3(0.0, 1.0, 0.0), saturate(water * 2.0)) + float3(-slope.x, 0.0, -slope.y) * (1.0 - water * u_Water2.x * lerp(0.25, 0.95, u_Sky.y)));

    // --- Reflections ---
    if (reflectivity > 0.0) {
        float3 r = reflect(rd, nRefl);
        float NdotV = saturate(dot(nRefl, -rd));
        float smoothness = max(max(max(puddle, water), wet * 0.35), polish);
        // Clean water: the mirror image wobbles by a quarter of the waves' slope (as the mirrored
        // direction above). The full slope (up to 0.13, 0.5 % of the screen) moved every pixel
        // of the half-res image by its own amount: the banners and stands came out torn into
        // strips and smeared, with the sky showing through between them.
        float2 distort = worldToViewDir(float3(slope.x, 0.0, slope.y)).xy * float2(1, -1) * (0.04 - water * u_Water2.x * 0.03);
        float4 ssr = tex2Dlod(s8, float4(uv + distort, 0, 0));
        // Rough wet asphalt and the polished dry track blur the reflection (5 taps): no
        // speckles from the half-res ray hits. Puddles and water stay sharp.
        float soften = max(polish, wet * (1.0 - max(puddle, water)));
        // Reflective water: half of a small disc (3 px) over the half-res trace fills its single-pixel
        // misses (the near water looked full of holes, my screen 359).
        if (u_Wave.z > 1.5) soften = max(soften, water * 0.5);
        // Reflection blur (u_Sky3.z): the dry track becomes a glossy sheen instead of a mirror.
        // Dry: always well blurred (at least 0.75 of ReflectionBlur's range), and what the trace hits
        // only as a faint gloss (a quarter): no sharp signs mirrored in a dry road.
        float blurDry = max(u_Sky3.z, 0.75 * dryOnly) * dry;
        soften = max(soften, blurDry);
        if (soften > 0.0) {
            // A disc of 8 taps, turned per pixel (TAA averages the turns into a smooth blur,
            // no offset copies of what is reflected).
            float radius = 3.0 + 22.0 * blurDry * blurDry;
            float turn = ign(vpos) * 6.2831853;
            float4 soft = ssr * 2.0;
            [loop] for (int k = 0; k < 8; k++) {
                float a = turn + k * 2.3999632; // golden angle
                float rr = radius * sqrt((k + 0.5) / 8.0);
                soft += tex2Dlod(s8, float4(uv + float2(cos(a), sin(a)) * rr * u_Screen.zw, 0, 0));
            }
            ssr = lerp(ssr, soft / 10.0, soften);
        }
        ssr.a *= 1.0 - (u_Nature.w < 1.0 ? 0.9 : 0.75) * dryOnly;
        // Standing water reads as a mirror even from above (the eye adapts to it). Puddles strongly
        // where they mirror objects and lights, gently where they only mirror the sky (a pale sky
        // everywhere made puddles look like camouflage patches). The game's water mirrors the sky as
        // much as what the trace hits: it took 0.1 where the trace showed the sky, reflections came and
        // went with the camera's angle, and looking down at the water left nothing of the sky in it
        // (my screens 191-194). The water's floor follows the angle (Fresnel): looking straight down
        // from high above it showed a starry sky in place of a sea (my screen 196).
        // Near the physical value now (0.15 grazing, 0.07 at 65 degrees): 0.25-0.4 laid the sky over the
        // dark water as one grey mirror sheet, no depth, shallows or waves (my screens 224/230).
        // What the trace hits (stands, pillars, bridges) still mirrors at 0.4: only the sky's part is low.
        // Clear water (WaterClarity shows its floor): the physical Fresnel, looking down the floor shows
        // (2 %, what the trace hits a little more), at a flat angle the mirror takes over (my screens
        // 312/313: the 0.4 floor laid the stands' mirror image over the pool seen from above).
        // In game (my screens 336/337, 340) what the water mirrors faded too soon with the camera's
        // angle: what the trace hits (stands, pillars, banners) mirrors at 30 % at least, the sky by
        // Schlick's curve with 4 % at least. (A wider curve for the sky too laid a pale sheet over the
        // pool in my previewer test of 336/337.)
        // Reflective (u_Wave.z 2, WaterLook): Stadium's pools have no floor, so what lies under the
        // surface shows nothing; looking down a little the mirror fell from 30 % (the trace's hits) to
        // 4 % (the sky) in one step where the trace stopped, a hard cut to dark water (my test of
        // water9). Here the water mirrors almost always: 80 % up to 60 degrees below the horizon, then
        // smoothly less, 12 % looking straight down (from 80 degrees), where the clear water shows.
        // By the view's angle to the flat water, not the waves' normal (no flicker between the two).
        float waterF = u_Wave.z > 1.5 ? lerp(0.8, 0.12, smoothstep(0.87, 0.985, -rd.y))
                     : u_Wave.z > 0.5 ? max(0.02 + 0.98 * pow(1.0 - NdotV, 5.0), lerp(0.04, 0.3, ssr.a))
                                      : lerp(lerp(0.15, 0.02, saturate(NdotV * 1.5)), 0.4, ssr.a);
        float F = max(0.02 + 0.98 * pow(1.0 - NdotV, 5.0), max(puddle * lerp(0.1, 0.4, ssr.a), water * waterF));
        F = max(F, polish * lerp(0.05, 0.55, ssr.a));
        // Where the reflection traced nothing: the sky we draw, in the mirrored direction. On screen
        // its own pixels (sharp stars, planets, the black hole), elsewhere the sky environment (s7:
        // the same sky all round). Before, off screen it was a plain average and a dark zenith: no
        // sky at the screen's left and right edges, none looking down, a hard edge at the horizon.
        float3 skyR = skyReflection(r, skyAvg, daylight);
        if (u_Sky.x > 0.5) {
            float4 env = tex2Dlod(s7e, float4(skyEnvUV(r), 0, 0));
            skyR = lerp(env.rgb, skyR, env.a);
            // Stars in the water: fine glints in the mirrored direction (the environment has none),
            // a pixel each, they move with the waves.
            float3 rv = worldToViewDir(r);
            if (rv.z > 0.01) {
                float2 suv = projectToUV(rv * 100.0) + distort * 2.0;
                // Fades out toward the screen's edges (no hard border in the water).
                float edge = saturate(min(min(suv.x, 1.0 - suv.x), min(suv.y, 1.0 - suv.y)) * 8.0);
                if (edge > 0.0) {
                    // Water smears what it mirrors up and down: three taps along the screen's
                    // vertical (a pasted, razor-sharp planet looked wrong).
                    float4 sky = 0;
                    [unroll] for (int k = 0; k < 3; k++) sky += tex2Dlod(s5, float4(suv + float2(0.0, (k - 1.0) * 0.011), 0, 0));
                    sky /= 3.0;
                    // Not on water: the waves moved the sky's sharp stars from pixel to pixel, a
                    // noise of flashing points (my screen 204); the water's stars are PS_ClearWater's glints.
                    skyR = lerp(skyR, sky.rgb, saturate(sky.a) * edge * 0.7 * (1.0 - water)); // < 0: an object's edge
                }
            }
            // The haze toward the horizon, as over the sky itself (the mirrored ray goes through the same air).
            if (!gameLight && u_Sky.y > 0.0) {
                float4 haze = nightHaze(r, daylight, skyAvg);
                // Only the air's own haze over the mirrored sky, not the horizon band (it smoothed the
                // mirrored clouds away: a flat sea at night, my screen 246).
                skyR = lerp(skyR, haze.rgb, min(haze.a, saturate(1.0 - horizonGlow(r.y) * 1.3)));
            }
            // The night below darkens the surfaces (x 0.16); the sky is already the night's: what it
            // mirrors stays as bright as the sky above the horizon (the water was black against it).
            skyR /= lerp(1.0, 0.16, u_Sky.y);
        }
        // Where the trace has nothing the water falls back halfway to the game's own water (it carries
        // the game's reflection), not to our sky alone: as a mirrored stand or bridge left the screen
        // or the trace with the camera's pitch, the water jumped from it to the bright sky (my screens
        // 193/194, 207/208).
        // (Not at night under our sky: the game's water is a flat grey there, my screen 246.)
        // With the game's own sky (sky mode 0) the game's water already mirrors that sky (clouds, dusk
        // band): all of it, not half with a flat average of the sky: the far sea was a grey sheet with a
        // dark band where the game's own sea mirrors the dusk (my screens 264 against 265, TMVS off).
        float gameWater = water * (u_Sky.x > 0.5 ? 0.5 * (1.0 - u_Sky.y) : 1.0);
        // Clear water under the game's sky: the fallback above is our own clear water (the game's mirror
        // went with its murk), so where the trace has nothing the water mirrored nothing (my screen 312:
        // a flat blue-green sheet up to the horizon). The game's sky where the mirrored direction meets
        // it on the screen.
        [branch] if (u_Wave.z > 0.5 && u_Sky.x < 0.5 && water > 0.0) {
            float3 rv = worldToViewDir(r);
            float2 suv = projectToUV(rv * 100.0);
            // Faded in as the mirrored direction comes forward (a hard line where it turned behind the
            // camera, 337).
            float edge = saturate(rv.z * 6.0) * saturate(min(min(suv.x, 1.0 - suv.x), min(suv.y, 1.0 - suv.y)) * 16.0);
            edge *= tex2Dlod(s1, float4(suv, 0, 0)).w >= SKY_Z ? 1.0 : 0.0;
            float3 skyS = toLinear(tex2Dlod(s0, float4(suv, 0, 0)).rgb);
            if (u_RealClouds.x > 0.5) skyS = cloudsOver(skyS, tex2Dlod(s6, float4(suv, 0, 0)));
            [branch] if (u_Wave.z > 1.5) {
                // Reflective: past the screen's top (and where an object the trace missed stands) the
                // sky is the one at the screen's top in that column (three taps, only the sky's), so
                // the mirror goes on into what lies above the screen instead of ending in dark water
                // (the water's own colour) at the screen's edges and looking down.
                float2 tuv = float2(clamp(rv.z > 0.01 ? suv.x : uv.x, 0.05, 0.95), 0.01);
                float3 top = 0;
                float n = 0.0;
                [unroll] for (int k = -1; k <= 1; k++) {
                    float2 q = tuv + float2(k * 0.04, 0.0);
                    float onSky = tex2Dlod(s1, float4(q, 0, 0)).w >= SKY_Z ? 1.0 : 0.0;
                    top += toLinear(tex2Dlod(s0, float4(q, 0, 0)).rgb) * onSky;
                    n += onSky;
                }
                skyR = lerp(n > 0.0 ? top / n : skyR, skyS, edge);
                // A third of the water's own colour in what the screen's top stands in for: the sky
                // there alone read as a pale, icy sheet with hard edges against what the trace mirrors
                // (my previewer test of 337/359).
                gameWater = 0.35 * (1.0 - edge);
            } else {
                skyR = lerp(skyR, skyS, edge);
                gameWater *= 1.0 - edge;
            }
        }
        float3 refl = lerp(lerp(skyR, toLinear(cGame), gameWater), ssr.rgb, ssr.a);
        c = lerp(c, refl, saturate(F * reflectivity * lerp(0.6, 1.0, smoothness)));
        // Sun glint (GGX): sharp on puddles and water, broad on wet asphalt.
        if (u_SunView.w > 0.5) {
            float rough = lerp(0.35, 0.05, smoothness);
            float a2 = rough * rough * rough * rough;
            float3 h = normalize(u_SunWorld.xyz - rd);
            float nh = saturate(dot(nRefl, h));
            float dd = nh * nh * (a2 - 1.0) + 1.0;
            float spec = min(a2 / (PI * dd * dd) * F * 0.25, 30.0) * saturate(dot(nRefl, u_SunWorld.xyz));
            c += u_SunColor.rgb * spec * reflectivity * shadow * daylight * 0.5;
        }
    }

    c = rainOnSurfaces(c, world, nWorld, dist, skyAvg.rgb * 0.8 + 0.04, puddle);

    c += l3.rgb; // one bounce of light (pass A)

    // Aerial perspective: exponential height fog lit by the sky and the sun. Haze distance
    // (u_Sky3.w) brings it nearer: the same haze over a shorter way.
    float density = (u_Atmo.x * 0.0009 + u_Snow.x * 0.005) * u_Sky3.w;
    float falloff = max(u_Atmo.y * 0.012, 1e-4);
    float camY = u_UpView.w;
    float rdy = rd.y;
    float fogAmount = density * exp(-camY * falloff) * (1.0 - exp(-dist * rdy * falloff)) / (abs(rdy) > 1e-4 ? rdy * falloff : 1e-4 * falloff);
    if (abs(rdy) <= 1e-4) fogAmount = density * exp(-camY * falloff) * dist;
    fogAmount = 1.0 - exp(-max(fogAmount, 0.0));
    float3 fogColor = lerp(u_SkyColor.rgb * 0.7 * (0.3 + 0.7 * daylight), skyAvg.rgb, skyAvg.a * 0.75);
    fogColor = lerp(fogColor, snowHaze(skyAvg.rgb), saturate(u_Snow.x * 0.6));
    if (u_SunView.w > 0.5) fogColor += sunScatter(rd, u_Atmo.z * 0.6) * daylight * volume.a;
    // At night under our sky the haze is our sky's colour at the horizon (before the night's
    // darkening below, hence the division): the far sea ran into the sky without a grey stripe.
    // Booster pads (selfLit) skip that darkening, so their haze is not divided either.
    if (!gameLight && u_Sky.y > 0.0 && u_Sky.x > 0.5) {
        float4 haze = nightHaze(float3(rd.x, 0.0, rd.z), daylight, skyAvg);
        fogColor = lerp(fogColor, haze.rgb / lerp(lerp(1.0, 0.16, u_Sky.y), 1.0, selfLit), u_Sky.y);
        fogAmount = max(fogAmount, 0.6 * horizonGlow(rd.y) * smoothstep(300.0, 1500.0, dist) * u_Sky.y);
    }
    c = lerp(c, fogColor, saturate(fogAmount));
    if (u_SunView.w > 0.5) c += volume.rgb;

    // Day-for-night for the night skies: darker, cooler, less saturated - but lights keep glowing.
    float night = u_Sky.y;
    float3 unlit = c;
    float3 moonlit = c * float3(0.035, 0.045, 0.07) * night * (0.5 + 0.5 * saturate(nWorld.y)) * (1.0 - saturate(fogAmount));
    // GameLight: where the game's lamps light the surface (its own light, s15), the darkening and
    // the moon's blue step back: the lamp-lit stays as bright and as warm as the game drew it,
    // everything else gets the night as before. Only where the game's light is the night's (a
    // night map or a map lit at midnight: no sun baked in to pass for a lamp).
    float lamp = 0.0;
    if (gameLight && night > 0.0 && u_Light2.y < -0.5) lamp = lampLight(uv, dist);
    lamp = max(lamp, selfLit);
    // (No "lamp > 0" test: with lamp 0 the line below is the else line, and the test cost the
    // GameLight entry point the slots the glare tame's taps above needed.)
    if (gameLight) c = lerp(c, luma(c) * float3(0.55, 0.72, 1.0), night * 0.55 * (1.0 - lamp)) * lerp(lerp(1.0, 0.16, night), 1.0, lamp);
    else {
        // Without the game's light (GameLight off, as in most games): on a night map what the game
        // drew brightly lit is lamp light (the night itself is dark there): the lamps' cones and
        // pools on the road and the headlights' keep most of their light. The night darkened them
        // with everything else: no light pools on the road at night (my screens 231/232).
        if (night > 0.0 && u_Light2.y < -0.5) lamp = max(smoothstep(0.1, 0.45, luma(toLinear(cGame))) * 0.8, selfLit);
        c = lerp(c, luma(c) * float3(0.55, 0.72, 1.0), night * 0.55 * (1.0 - lamp)) * lerp(lerp(1.0, 0.16, night), 1.0, lamp);
    }
    // A little moonlight and sky light: under the night's darkening the islands were black shapes.
    if (!gameLight) c += moonlit;
    // A black hole in the sky is the brightest light around: warm light on everything that
    // faces it, and the haze glows towards it.
    float4 bh = blackHoleLight();
    if (bh.w > 0.0) {
        float3 bhColor = float3(1.0, 0.8, 0.6) * bh.w;
        c += unlit * bhColor * saturate(dot(nWorld, bh.xyz) * 0.8 + 0.2) * 0.35;
        c += bhColor * pow(saturate(dot(rd, bh.xyz)), 6.0) * saturate(fogAmount * 2.0 + 0.05) * 0.4;
    }
    c += glow * (1.0 - 0.6 * saturate(fogAmount)); // lights shine through the haze
    // The game's glows, brighter by the highlight boost (light source intensity).
    if (engine) c += added * (1.0 + u_Rays.w * u_Engine.y) * (1.0 - 0.6 * saturate(fogAmount));
    // Floodlights (their own strength) and LampGlare (this part of them is spread around the lamp
    // in the final pass instead): taken off or added on. A branch: without it the line above came
    // out a bit different, 1 in 255 on a few pixels.
    // Lamp glare takes only the lamps' bright cores (lampCore): it took all the light the game adds,
    // the lamps' cones on the road and the headlights' beams and pools with it, and spread it thin
    // in the final pass (no light pools at night, dim headlights: my screens 231/232). Floodlights
    // below 1 still take a part of everything. u_Water2.w = Floodlights, y = 1 - Floodlights x (1 -
    // the glare's part).
    [branch] if (engine && u_Water2.y != 0.0) {
        float glareTaken = u_Water2.w > 0.0 ? 1.0 - (1.0 - u_Water2.y) / u_Water2.w : 0.0;
        float taken = saturate(1.0 - u_Water2.w) + u_Water2.w * glareTaken * lampCore(added);
        c -= added * (1.0 + u_Rays.w * u_Engine.y) * (1.0 - 0.6 * saturate(fogAmount)) * taken;
    }
    // Light the game added on top (headlight pools) is no darker than the game drew it: the
    // night darkening turned the pools grey and flat. Only the part the game added (above
    // the night-darkened surface), a little below its brightness so it keeps a falloff.
    // Lightning: a cold flash over everything (surfaces facing up and the haze most).
    if (u_Light2.z > 0.0) c += (c * 2.5 + fogColor * 0.4 * fogAmount + 0.01) * float3(0.8, 0.85, 1.0) * u_Light2.z * (0.6 + 0.4 * saturate(nWorld.y));

    if (u_Weather.y > 0.0) c += (skyAvg.rgb * 0.8 + u_SunColor.rgb * daylight * 0.15 + 0.03) * streaks;
    if (u_Snow.x > 0.0) c = lerp(c, snowHaze(skyAvg.rgb), veil * 0.7);
    // An object pixel at our sky's edge (skyPass, skyEdge): the object's share of it kept, ours for the rest.
    if (u_Sky.x > 0.5) {
        float4 edgeSky = tex2Dlod(s5, float4(uv, 0, 0));
        if (edgeSky.a < -0.5) c = c * (-1.0 - edgeSky.a) + edgeSky.rgb;
    }
    return float4(c, 1);
}

float4 PS_Lighting(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 { return lighting(uv, vpos, false, false); }
float4 PS_LightingEngine(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 { return lighting(uv, vpos, true, false); }
float4 PS_LightingGameLight(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 { return lighting(uv, vpos, true, true); }
SurfaceOut PS_LightSurface(float2 uv : TEXCOORD0, float2 vpos : VPOS) { return lightingSurface(uv, vpos, false, false); }
SurfaceOut PS_LightSurfaceEngine(float2 uv : TEXCOORD0, float2 vpos : VPOS) { return lightingSurface(uv, vpos, true, false); }
SurfaceOut PS_LightSurfaceGameLight(float2 uv : TEXCOORD0, float2 vpos : VPOS) { return lightingSurface(uv, vpos, true, true); }

// ---------------------------------------------------------------------------------
// Neon light spill: coloured light sources light up the surfaces around them.
// Quarter-res light buffer, blurred over a world-space radius, depth-aware.
// ---------------------------------------------------------------------------------
// s0 = scene colour (sRGB, bilinear), s1 = full normal/depth. out.rgb = light, out.a = view z
float4 PS_SpillDown(float2 uv : TEXCOORD0) : COLOR0 {
    float3 sum = 0, strongest = 0;
    float zmin = SKY_Z;
    // Four bilinear taps cover the whole 4x4 block, so thin far-away strips aren't missed.
    [unroll] for (int j = 0; j < 2; j++) {
        [unroll] for (int i = 0; i < 2; i++) {
            float2 suv = uv + (float2(i, j) * 2.0 - 1.0) * u_Screen.zw;
            float3 c = toLinear(tex2Dlod(s0, float4(suv, 0, 0)).rgb);
            float4 nd = tex2Dlod(s1, float4(suv, 0, 0));
            float peak = max(c.r, max(c.g, c.b));
            float sat = (peak - min(c.r, min(c.g, c.b))) / max(peak, 1e-3);
            // Strongly coloured, bright: neon. (White lamps light things too, but white
            // also means sun glare and white paint - leave those out.)
            float low = lerp(0.45, 0.28, saturate((nd.w - 20.0) / 150.0));
            float e = smoothstep(0.45, 0.8, sat) * smoothstep(low, low + 0.4, peak) * (nd.w < SKY_Z ? 1.0 : 0.0);
            // The car's paint is bright and coloured too, but it is no lamp.
            if (e > 0.0) e *= 1.0 - onCar(worldPosition(viewPosition(suv, nd.w)));
            sum += c * e;
            strongest = max(strongest, c * e);
            zmin = min(zmin, nd.w);
        }
    }
    // Half average, half brightest: a strip one pixel wide still lights its surroundings.
    return float4(lerp(sum * 0.25, strongest, 0.5), zmin);
}

// EngineLights: the light comes from what the game drew as light, as in the lighting pass,
// not from bright colours (floodlit grass, banners and car paint passed for neon): what its
// additive draws added (halos, floodlight heads, start lights), the lamp material, and the neon
// strips (block material to the game, found by colour) by their glow (BorderGlow). Each in
// its own colour; white lamps light things too, white paint is no source any more.
//   s0 = the game's float image (bilinear), s14 = its added light (bilinear), s1, s13 as above
float4 PS_SpillDownEngine(float2 uv : TEXCOORD0) : COLOR0 {
    float3 sum = 0, strongest = 0;
    float zmin = SKY_Z;
    [unroll] for (int j = 0; j < 2; j++) {
        [unroll] for (int i = 0; i < 2; i++) {
            float2 suv = uv + (float2(i, j) * 2.0 - 1.0) * u_Screen.zw;
            float3 cGame = tex2Dlod(s0, float4(suv, 0, 0)).rgb;
            float3 c = toLinear(cGame);
            float3 added = 0;
            if (u_Engine.x > 0.5) {
                float3 surface = toLinear(max(cGame - tex2Dlod(s14, float4(suv, 0, 0)).rgb, 0.0));
                added = max(c - surface, 0.0);
                c = surface;
            }
            float4 nd = tex2Dlod(s1, float4(suv, 0, 0));
            float4 mat = u_Mat.x > 0.5 ? tex2Dlod(s13, float4(suv, 0, 0)) : float4(0, 0, 0, 0);
            float peak = max(c.r, max(c.g, c.b));
            // The lamp material's bright parts, the same ramp as its glow in the lighting pass.
            float lamp = mat.r * saturate(peak * u_Clean.z + u_Clean.w);
            float neon = neonStripAt(suv, c, length(viewPosition(suv, nd.w)), mat) * u_Engine.w;
            // On the 0..1 range the guess had: the float image's 2..3 would burn the road white.
            // Floodlights (u_Water2.w): the lamps light their surroundings by their own strength.
            float3 light = max(min(added * u_Water2.w, 1.0), min(c, 1.0) * max(lamp, neon)) * (nd.w < SKY_Z ? 1.0 : 0.0);
            // White lamps light less than coloured ones, as they glow less: the stadium's rows of
            // floodlights washed the roof around them out to a white haze.
            float lp = max(light.r, max(light.g, light.b));
            light *= lerp(0.6, 1.0, smoothstep(0.25, 0.6, (lp - min(light.r, min(light.g, light.b))) / max(lp, 1e-3)));
            sum += light;
            strongest = max(strongest, light);
            zmin = min(zmin, nd.w);
        }
    }
    return float4(lerp(sum * 0.25, strongest, 0.5), zmin);
}

// Quality 2: the spill's sources pixel by pixel (full res), the same tests as the two passes
// above but on each pixel instead of the mean of 2x2 (PS_SpillDownSource then takes them down).
// Far away a neon strip is 1-2 px high: averaged with the dark wall beside it first, it counted or
// not by where it fell in the 4x4 block, and the blue light on the wall flickered as the camera
// crept towards it (my test, A01 at night). out.rgb = light (linear)
float4 PS_SpillSource(float2 uv : TEXCOORD0) : COLOR0 {
    float z = tex2Dlod(s1, float4(uv, 0, 0)).w;
    float3 c = toLinear(tex2Dlod(s0, float4(uv, 0, 0)).rgb);
    float peak = max(c.r, max(c.g, c.b));
    float sat = (peak - min(c.r, min(c.g, c.b))) / max(peak, 1e-3);
    float low = lerp(0.45, 0.28, saturate((z - 20.0) / 150.0));
    float e = smoothstep(0.45, 0.8, sat) * smoothstep(low, low + 0.4, peak) * (z < SKY_Z ? 1.0 : 0.0);
    // The car's paint is bright and coloured too, but it is no lamp.
    [branch] if (e > 0.0) e *= 1.0 - onCar(worldPosition(viewPosition(uv, z)));
    return float4(c * e, 0);
}

// EngineLights, as PS_SpillDownEngine. s0 = the game's float image, s14 = its added light, s1, s13
// neonPass: the neon strips' light from PS_NeonGlow (s2), x BorderGlow (u_Pass0.x).
float4 spillSourceEngine(float2 uv, uniform bool neonPass) {
    float z = tex2Dlod(s1, float4(uv, 0, 0)).w;
    float3 cGame = tex2Dlod(s0, float4(uv, 0, 0)).rgb;
    float3 c = toLinear(cGame);
    float3 added = 0;
    if (u_Engine.x > 0.5) {
        float3 surface = toLinear(max(cGame - tex2Dlod(s14, float4(uv, 0, 0)).rgb, 0.0));
        added = max(c - surface, 0.0);
        c = surface;
    }
    float4 mat = u_Mat.x > 0.5 ? tex2Dlod(s13, float4(uv, 0, 0)) : float4(0, 0, 0, 0);
    float peak = max(c.r, max(c.g, c.b));
    float lamp = mat.r * saturate(peak * u_Clean.z + u_Clean.w);
    float neon = neonPass ? 0.0 : neonStripAt(uv, c, length(viewPosition(uv, z)), mat) * u_Engine.w;
    float3 light = max(min(added * u_Water2.w, 1.0), min(c, 1.0) * max(lamp, neon));
    float3 strips = tex2Dlod(s2, float4(uv, 0, 0)).rgb;
    if (neonPass) light = max(light, strips * strips * u_Pass0.x);
    light *= z < SKY_Z ? 1.0 : 0.0;
    float lp = max(light.r, max(light.g, light.b));
    light *= lerp(0.6, 1.0, smoothstep(0.25, 0.6, (lp - min(light.r, min(light.g, light.b))) / max(lp, 1e-3)));
    return float4(light, 0);
}
float4 PS_SpillSourceEngine(float2 uv : TEXCOORD0) : COLOR0 { return spillSourceEngine(uv, false); }
float4 PS_SpillSourceNeon(float2 uv : TEXCOORD0) : COLOR0 { return spillSourceEngine(uv, true); }

// Quality 2 (EngineLights, BorderGlow): the neon strips' glow by how much of a strip each pixel
// covers. Far away a strip is 1-2 px high and the game blends it over two rows wherever it doesn't
// sit on one (texture filtering, MSAA): neonStrip() on each pixel took the half-blue, half-frame
// pixels for no strip, and the strips' glow (the bloom and the spill on the wall between them)
// pulsed as the camera crept towards them (my test, A01 at night). Here a pixel that is part of
// a strip with a neighbour counts by its share of the strip's blue: the two halves add up to the
// whole strip wherever it falls. A pixel neonStrip() takes on its own keeps its old glow.
//   The game's float image less its added light, in its own (display) values: blends are linear
//   there. s0, s14 point sampled.
float3 neonSurface(float2 uv) {
    float3 g = tex2Dlod(s0, float4(uv, 0, 0)).rgb;
    if (u_Engine.x > 0.5) g = max(g - tex2Dlod(s14, float4(uv, 0, 0)).rgb, 0.0);
    return g;
}
// The four neighbours: below, above, right, left.
float2 neonStep(int k) { return k == 0 ? float2(0, 1) : (k == 1 ? float2(0, -1) : (k == 2 ? float2(1, 0) : float2(-1, 0))); }
// How much bluer than its red and green: a neutral frame or wall blended in adds nothing.
float neonExcess(float3 g) { return max(g.b - max(g.r, g.g), 0.0); }

// The neon material (u_Neon.x 1, the only way this pass runs): the mask's g is 0 on the strips'
// materials and above 0.1 on everything else (Pipeline::kNotNeonG), the test neonStrip() makes.
float neonMaterialAt(float2 uv) { return tex2Dlod(s13, float4(uv, 0, 0)).g < 0.1 ? 1.0 : 0.0; }

// s0 = the game's float image, s14 = its added light (both point), s1 = full normal/depth,
// s13 = materials. out.rgb = the square root of the strips' light in the pixel (linear, as the
// lighting pass's neon glow before its x 0.75, BorderGlow and the highlight boost): 8 bits a
// channel, half the bandwidth, and the root keeps the faint far ones apart.
// Only pixels of a neon material glow (the road borders' and curbs' textures; the engine tells
// them, Material::Neon), and only their neighbours of a neon material lend them a share: a blue
// floor, the lanes' paint or the start banner's letters are another material however blue and
// bright they are. The colour only says how much of the material's texture is its blue strip and
// how bright it glows. (Before, an 8 m ring of the same blue around the pixel told a floor from a
// strip: from far away and at some angles the floors still glowed, capture_116, 121, 124.)
float4 PS_NeonGlow(float2 uv : TEXCOORD0) : COLOR0 {
    // Most of the screen has no blue at all: done after one read (no glow without a share of it).
    [branch] if (neonExcess(tex2Dlod(s0, float4(uv, 0, 0)).rgb) <= 0.01) return 0;
    float4 mat = u_Mat.x > 0.5 ? tex2Dlod(s13, float4(uv, 0, 0)) : float4(0, 0, 0, 0);
    [branch] if (mat.g >= 0.1) return 0;
    float z = tex2Dlod(s1, float4(uv, 0, 0)).w;
    float dist = length(viewPosition(uv, z));
    float3 gp = neonSurface(uv);
    float3 cp = toLinear(gp);
    float3 glow = min(cp, 1.0) * neonStrip(cp, dist, mat);
    float exP = neonExcess(gp);
    [branch] if (exP > 0.01 && z < SKY_Z) {
        float3 gn[4];
        float exN[4], own[4];
        [unroll] for (int k = 0; k < 4; k++) {
            float2 nuv = uv + neonStep(k) * u_Screen.zw;
            gn[k] = neonSurface(nuv);
            own[k] = neonMaterialAt(nuv);
            exN[k] = neonExcess(gn[k]) * own[k];
        }
        [unroll] for (int j = 0; j < 4; j++) {
            // Another material next door lends nothing (its blue is no strip's).
            // A strip on its own next door (the edge of a wide one): this pixel's share of its blue.
            float3 cn = toLinear(gn[j]);
            glow = max(glow, min(cn, 1.0) * neonStrip(cn, dist, mat) * saturate(exP / max(exN[j], 1e-3)) * own[j]);
            // A thin one split over the two: their blue together, less the neighbour's grey (the
            // frame's share of it). Only with no blue on either side of the pair: inside a wide
            // blue band (the curbs) two pixels are just twice its colour.
            float outside = max(exN[j % 2 == 0 ? j + 1 : j - 1], neonExcess(neonSurface(uv + neonStep(j) * 2.0 * u_Screen.zw)));
            float alone = saturate(2.0 - 3.0 * outside / max(exP + exN[j], 1e-3));
            float3 cs = toLinear(gp + gn[j] - min(gn[j].r, min(gn[j].g, gn[j].b)));
            glow = max(glow, min(cs, 1.0) * neonStrip(cs, dist, mat) * saturate(exP / max(exP + exN[j], 1e-3)) * alone * own[j]);
        }
        // Inside a wide band (all four neighbours of a neon material and about as blue): the curb's
        // own blue, whatever white the game's sheen mixed in (neonBand), and only its blue glows
        // (the white taken off: the sheen is no light of the strip's). A thin strip's rows next
        // to the frame have the frame above or below: as before.
        float inside = smoothstep(0.3, 0.6, min(min(exN[0], exN[1]), min(exN[2], exN[3])) / exP);
        [branch] if (inside > 0.0) glow = max(glow, min(cp - min(cp.r, min(cp.g, cp.b)), 1.0) * neonBand(cp, dist, mat) * inside);
    }
    return float4(z < SKY_Z ? sqrt(glow) : 0.0, 0);
}

// The sources found above to quarter res: s0 = them (bilinear), s1 = full normal/depth. Half
// the block's mean (its four 2x2 taps), half the brightest 2x2 over the block and half of each
// neighbour's, by a tent (1 at 1 px from the centre, 0.5 at 3 px: the two blocks that see a 2x2
// weigh it 1.5 together wherever it is), so a strip crossing from one block to the next hands its
// light over instead of lighting both or switching. A plain brightest of the block's own four
// still flickered at about three quarters of the old strength. Neighbours' light only from about
// the block's depth: a strip in front gives the background behind it no light.
float4 PS_SpillDownSource(float2 uv : TEXCOORD0) : COLOR0 {
    float3 sum = 0, strongest = 0;
    float zmin = SKY_Z;
    [unroll] for (int k = 0; k < 4; k++) {
        float2 suv = uv + (float2(k % 2, k / 2) * 2.0 - 1.0) * u_Screen.zw;
        float3 light = tex2Dlod(s0, float4(suv, 0, 0)).rgb;
        sum += light;
        strongest = max(strongest, light);
        zmin = min(zmin, tex2Dlod(s1, float4(suv, 0, 0)).w);
    }
    [unroll] for (int j = 0; j < 4; j++) {
        [unroll] for (int i = 0; i < 4; i++) {
            float2 d = float2(i, j) * 2.0 - 3.0;
            if (abs(d.x) < 2.0 && abs(d.y) < 2.0) continue; // the block's own, above
            float2 suv = uv + d * u_Screen.zw;
            float2 w = abs(d) < 2.0 ? 1.0 : 0.5;
            float z = tex2Dlod(s1, float4(suv, 0, 0)).w;
            float3 light = tex2Dlod(s0, float4(suv, 0, 0)).rgb;
            strongest = max(strongest, light * (w.x * w.y * exp(-abs(z - zmin) / (0.25 * zmin + 0.5))));
        }
    }
    // A little less: the blocks beside a strip get its light too now (A01's wall came out 7 %
    // brighter without it).
    return float4(lerp(sum * 0.25, strongest, 0.5) * 0.93, zmin);
}

// s0 = light buffer, u_Pass0.xy = direction * texel. Radius scales with 1/z (about 3 m).
float4 PS_SpillBlur(float2 uv : TEXCOORD0) : COLOR0 {
    float4 center = tex2Dlod(s0, float4(uv, 0, 0));
    float z = min(center.a, 2000.0);
    float pxPerMetre = abs(u_Proj.y) * u_Screen.y * 0.25 * 0.5 / z;  // quarter-res pixels
    // At least a few pixels: far away the glow must stay visible, not shrink to nothing.
    float stepPx = clamp(3.0 * pxPerMetre / 6.0, 1.6, 12.0);
    float3 sum = 0;
    float wsum = 0;
    [unroll] for (int i = -6; i <= 6; i++) {
        float4 s = tex2Dlod(s0, float4(uv + u_Pass0.xy * i * stepPx, 0, 0));
        float w = exp(-i * i / 18.0) * exp(-abs(s.a - center.a) / (0.25 * z + 0.5));
        sum += s.rgb * w;
        wsum += w;
    }
    // Normalised by the kernel, not by the depth-rejected weights: light from a strip
    // must fall off, not be renormalised up.
    return float4(sum / 6.4, center.a);
}

// The spill over frames: s0 = this frame's (blurred, view z in a), s1 = the last result,
// u_Pass0.x = history valid. Each frame finds its sources anew in a quarter-res image: a strip
// that crosses a texel edge, a highlight on it that changes its colour, the car passing in front
// of it switched light on the wall on and off from one frame to the next (my report: "the blue
// light flickers a bit on the wall" driving along it). Averaged over about four frames, where the
// history is the same surface; it may only differ from this frame's light by a third, so a light
// that goes (or moves with a car) leaves no trail. A still image comes out as before.
float4 PS_SpillTemporal(float2 uv : TEXCOORD0) : COLOR0 {
    float4 current = tex2Dlod(s0, float4(uv, 0, 0));
    float z = current.a;
    if (u_Pass0.x < 0.5 || z >= SKY_Z) return current;
    float prevZ;
    float2 prevUV = reproject(worldPosition(viewPosition(uv, z)), prevZ);
    if (any(prevUV < 0.0) || any(prevUV > 1.0)) return current;
    float4 history = tex2Dlod(s1, float4(prevUV, 0, 0));
    float error = abs(history.a - prevZ) / max(prevZ, 0.1);
    float weight = lerp(0.3, 1.0, smoothstep(0.04, 0.12, error));
    // As far as this frame's neighbourhood reaches, and a third of its light around that.
    float2 t = u_Screen.zw * 4.0 * 1.5; // quarter res
    float3 lo = current.rgb, hi = current.rgb;
    [unroll] for (int k = 0; k < 4; k++) {
        float2 o = k == 0 ? float2(t.x, 0) : (k == 1 ? float2(-t.x, 0) : (k == 2 ? float2(0, t.y) : float2(0, -t.y)));
        float3 n = tex2Dlod(s0, float4(uv + o, 0, 0)).rgb;
        lo = min(lo, n);
        hi = max(hi, n);
    }
    float3 margin = (hi - lo) * 0.25 + current.rgb * 0.33 + 0.002;
    history.rgb = clamp(history.rgb, lo - margin, hi + margin);
    return float4(lerp(history.rgb, current.rgb, weight), z);
}

// ---------------------------------------------------------------------------------
// Cinematic: depth of field and camera motion blur (HDR, before bloom).
// ---------------------------------------------------------------------------------
// Auto focus (1x1): what's in the middle of the frame, a little below the centre (the car
// or the road ahead), smoothed over time.
//   s0 = full normal/depth, s1 = previous focus, u_Pass0.x = blend, u_Pass0.y = reset
// u_Pass0.zw: the point clicked in the photo mode (uv), negative = the car / the road ahead.
float4 PS_Focus(float2 uv : TEXCOORD0) : COLOR0 {
    float focus = u_Cine.z;
    if (focus <= 0.0) {
        float inv = 0.0;
        bool clicked = u_Pass0.z >= 0.0;
        float2 at = clicked ? u_Pass0.zw : float2(0.5, 0.56);
        float spread = clicked ? 0.006 : 0.05;
        [unroll] for (int j = -1; j <= 1; j++) {
            [unroll] for (int i = -1; i <= 1; i++) {
                float z = tex2Dlod(s0, float4(at + float2(i, j) * spread, 0, 0)).w;
                inv += 1.0 / min(z, 3000.0);
            }
        }
        focus = 9.0 / inv;
        // DofAutofocus Car: u_Pass1.xyz = the player's car from the engine (world, about its
        // wheel centres), w = 1. Projected with this frame's camera; off screen or behind the
        // camera the middle above stays. The car's own pixels: a 5x5 grid over a metre each
        // side of its middle, only depths close to the car's distance count (the road beside
        // it, the sky, a pillar in front don't). None of them (all of it hidden): the car's
        // distance itself, so it is sharp when it comes out and the thing in front blurs.
        if (u_Pass1.w > 0.5) {
            float3 car = worldToViewDir(u_Pass1.xyz + float3(0.0, 0.3, 0.0) - cameraWorld());
            float2 carAt = projectToUV(car);
            if (car.z > 0.5 && all(abs(carAt - 0.5) < 0.47)) {
                float2 step = float2(u_Proj.x, u_Proj.y) * 0.25 / car.z; // 0.5 m in uv (ndc / 2)
                float tolerance = max(2.5, 0.1 * car.z);
                float carInv = 0.0, count = 0.0;
                [unroll] for (int cj = -2; cj <= 2; cj++) {
                    [unroll] for (int ci = -2; ci <= 2; ci++) {
                        float z = tex2Dlod(s0, float4(carAt + float2(ci, cj) * step, 0, 0)).w;
                        if (abs(z - car.z) < tolerance) {
                            carInv += 1.0 / z;
                            count += 1.0;
                        }
                    }
                }
                focus = count > 0.0 ? count / carInv : car.z;
            }
        }
    }
    float previous = tex2Dlod(s1, float4(0.5, 0.5, 0, 0)).r;
    if (u_Pass0.y > 0.5 || !(previous > 0.0 && previous < 1e5)) previous = focus;
    return float4(lerp(previous, focus, u_Pass0.x), 0, 0, 1);
}

// Signed blur radius in pixels (negative = in front of the focus plane).
float circleOfConfusion(float z, float focus) {
    float maxPx = u_Cine.w * u_Screen.y / 1080.0;
    return clamp((1.0 - focus / max(z, 0.1)) * u_Cine.y * 2.5, -1.0, 1.0) * maxPx;
}

// Gathered bokeh (half res). s0 = HDR, s1 = half normal/depth, s2 = focus (1x1)
// out.rgb = blurred colour, out.a = how much blur covers this pixel (0..1)
// u_Pass0.x = samples (16, photo mode 64), u_Pass0.y = how much each pixel's spiral is turned at random,
// u_Pass0.z = radius (1; 0.3 for the smoothing pass)
float4 PS_DofBlur(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float focus = tex2Dlod(s2, float4(0.5, 0.5, 0, 0)).r;
    float z = tex2Dlod(s1, float4(uv, 0, 0)).w;
    float coc = abs(circleOfConfusion(z, focus));
    float maxPx = u_Cine.w * u_Screen.y / 1080.0;
    float reachPx = maxPx * u_Pass0.z;
    float3 sum = tex2Dlod(s0, float4(uv, 0, 0)).rgb;
    float wsum = 1.0;
    float foreground = 0.0;
    float rot = ign(vpos) * 6.2832 * u_Pass0.y;
    const int N = (int)u_Pass0.x;
    // Golden-angle spiral; the direction is rotated incrementally (no sin/cos per tap).
    float2 dir = float2(cos(rot), sin(rot));
    const float2x2 golden = float2x2(-0.737369, -0.675490, 0.675490, -0.737369);
    [loop] for (int i = 0; i < N; i++) {
        float r = sqrt((i + 0.5) / N) * reachPx;
        dir = mul(golden, dir);
        float2 suv = uv + dir * r * u_Screen.zw;
        float sz = tex2Dlod(s1, float4(suv, 0, 0)).w;
        float scoc = abs(circleOfConfusion(sz, focus));
        // A sample counts if its blur disc reaches this pixel. Sharp foreground can't be
        // pulled over by blurry background.
        bool inFront = sz < z;
        float reach = inFront ? scoc : min(scoc, coc);
        float w = saturate(reach - r + 1.0);
        if (inFront) foreground = max(foreground, w * saturate(scoc / maxPx * 4.0));
        sum += tex2Dlod(s0, float4(suv, 0, 0)).rgb * w;
        wsum += w;
    }
    return float4(sum / wsum, max(saturate(coc / maxPx * 4.0), foreground));
}

float3 dofComposite(float2 uv) {
    float3 sharp = tex2Dlod(s0, float4(uv, 0, 0)).rgb;
    if (u_Cine.y <= 0.0) return sharp;
    float4 blur = tex2Dlod(s1, float4(uv, 0, 0));
    return lerp(sharp, blur.rgb, smoothstep(0.05, 0.35, blur.a));
}

// DOF composite + camera motion blur (full res).
//   s0 = HDR (sharp), s1 = DOF (half), s2 = full normal/depth
float4 PS_Cinematic(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float3 c = dofComposite(uv);
    if (u_Cine.x <= 0.0 || u_Temporal.y < 0.5) return float4(c, 1);
    float z = tex2Dlod(s2, float4(uv, 0, 0)).w;
    float prevZ;
    float2 prevUV = reproject(worldPosition(viewPosition(uv, min(z, 20000.0))), prevZ);
    // Velocity from the camera motion; anything close to a chase camera (the car) moves
    // with it and stays sharp.
    float2 vel = (uv - prevUV) * u_Cine.x * smoothstep(5.0, 14.0, z);
    float len = length(vel);
    if (len > 0.025) vel *= 0.025 / len;
    if (len * u_Screen.x < 0.75) return float4(c, 1);
    float jitter = ign(vpos) - 0.5;
    float3 sum = c;
    float wsum = 1.0;
    [loop] for (int i = 0; i < 10; i++) {
        float2 suv = saturate(uv + vel * ((i + 0.5 + jitter) / 10.0 - 0.5));
        float sz = tex2Dlod(s2, float4(suv, 0, 0)).w;
        // Don't smear the (sharp) car into the moving background.
        float w = (sz < z * 0.8 && sz < 14.0) ? 0.0 : 1.0;
        sum += dofComposite(suv) * w;
        wsum += w;
    }
    return float4(sum / wsum, 1);
}

// ---------------------------------------------------------------------------------
// Volumetric light shafts (half res): occluder mask then radial blur toward the sun.
// ---------------------------------------------------------------------------------
// s0 = HDR, s1 = full normal/depth
float4 PS_RayMask(float2 uv : TEXCOORD0) : COLOR0 {
    float z = tex2Dlod(s1, float4(uv, 0, 0)).w;
    if (z < SKY_Z) return 0;
    float3 rd = viewToWorldDir(normalize(viewPosition(uv, 1.0)));
    float mu = saturate(dot(rd, u_SunWorld.xyz));
    float3 c = tex2Dlod(s0, float4(uv, 0, 0)).rgb;
    float window = pow(mu, 12.0) * 0.6 + pow(mu, 120.0) * 0.45;
    return float4(min(c, 1.5) * window + u_SunColor.rgb * pow(mu, 40.0) * 0.25, 1);
}

// s0 = mask/previous blur, u_Pass0.x = step scale, u_Pass0.y = decay
float4 PS_RayBlur(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    const int SAMPLES = 28;
    float2 delta = (uv - u_SunScreen.xy) * u_Pass0.x / SAMPLES;
    float2 suv = uv - delta * ign(vpos);
    float3 sum = 0;
    float weight = 1.0;
    float wsum = 0;
    [loop] for (int i = 0; i < SAMPLES; i++) {
        sum += tex2Dlod(s0, float4(suv, 0, 0)).rgb * weight;
        wsum += weight;
        weight *= u_Pass0.y;
        suv -= delta;
    }
    return float4(sum / max(wsum, 1e-3), 1);
}

// ---------------------------------------------------------------------------------
// Bloom: 13-tap downsample (Karis average on the first level), tent upsample.
// ---------------------------------------------------------------------------------
float3 karis(float3 a, float3 b, float3 c, float3 d) {
    float wa = 1.0 / (1.0 + luma(a)), wb = 1.0 / (1.0 + luma(b));
    float wc = 1.0 / (1.0 + luma(c)), wd = 1.0 / (1.0 + luma(d));
    return (a * wa + b * wb + c * wc + d * wd) / (wa + wb + wc + wd);
}

// s0 = source, u_Pass0.xy = source texel, u_Pass0.z = first level (Karis + threshold)
float4 PS_BloomDown(float2 uv : TEXCOORD0) : COLOR0 {
    float2 t = u_Pass0.xy;
    float3 a = tex2D(s0, uv + t * float2(-2, -2)).rgb;
    float3 b = tex2D(s0, uv + t * float2(0, -2)).rgb;
    float3 c = tex2D(s0, uv + t * float2(2, -2)).rgb;
    float3 d = tex2D(s0, uv + t * float2(-1, -1)).rgb;
    float3 e = tex2D(s0, uv + t * float2(1, -1)).rgb;
    float3 f = tex2D(s0, uv + t * float2(-2, 0)).rgb;
    float3 g = tex2D(s0, uv).rgb;
    float3 h = tex2D(s0, uv + t * float2(2, 0)).rgb;
    float3 i = tex2D(s0, uv + t * float2(-1, 1)).rgb;
    float3 j = tex2D(s0, uv + t * float2(1, 1)).rgb;
    float3 k = tex2D(s0, uv + t * float2(-2, 2)).rgb;
    float3 l = tex2D(s0, uv + t * float2(0, 2)).rgb;
    float3 m = tex2D(s0, uv + t * float2(2, 2)).rgb;
    float3 result;
    if (u_Pass0.z > 0.5) {
        result = karis(d, e, i, j) * 0.5 + karis(a, b, f, g) * 0.125 + karis(b, c, g, h) * 0.125 +
                 karis(f, g, k, l) * 0.125 + karis(g, h, l, m) * 0.125;
        // Soft threshold: keep mostly the bright part, but let a little of everything glow.
        float br = max(result.r, max(result.g, result.b));
        float soft = clamp(br - 0.6, 0.0, 0.8);
        soft = soft * soft / (4.0 * 0.4 + 1e-4);
        float contrib = max(soft, br - 1.0) / max(br, 1e-4);
        result *= lerp(0.08, 1.0, saturate(contrib));
    } else {
        result = (d + e + i + j) * 0.125 + (a + c + k + m) * 0.03125 + (b + f + h + l) * 0.0625 + g * 0.125;
    }
    return float4(result, 1);
}

// s0 = lower (smaller) level, s1 = current level, u_Pass0.xy = lower texel, u_Pass0.z = radius
float4 PS_BloomUp(float2 uv : TEXCOORD0) : COLOR0 {
    float2 t = u_Pass0.xy;
    float3 s = tex2D(s0, uv + t * float2(-1, -1)).rgb + tex2D(s0, uv + t * float2(1, -1)).rgb +
               tex2D(s0, uv + t * float2(-1, 1)).rgb + tex2D(s0, uv + t * float2(1, 1)).rgb;
    s += (tex2D(s0, uv + t * float2(0, -1)).rgb + tex2D(s0, uv + t * float2(-1, 0)).rgb +
          tex2D(s0, uv + t * float2(1, 0)).rgb + tex2D(s0, uv + t * float2(0, 1)).rgb) * 2.0;
    s += tex2D(s0, uv).rgb * 4.0;
    s /= 16.0;
    return float4(tex2D(s1, uv).rgb + s * u_Pass0.z, 1);
}

// ---------------------------------------------------------------------------------
// Lamp glare (LampGlare, LampHaze; EngineLights): the lamps' own light, spread wide and soft.
// The bloom spreads everything bright (the neon borders too) and mostly close by; this takes
// only the light the game's additive draws added (floodlight heads and their halos, start
// lights, car lights), not the lamp material (screens, banners, lit walls) or the neon strips.
// Quarter resolution, then a pyramid from an eighth down to 1/128.
// ---------------------------------------------------------------------------------
// The haze between the camera and a point `dist` away along rd (0..1): the lighting pass's
// aerial perspective (written out there: it is at its instruction limit).
float hazeAmount(float3 rd, float dist) {
    float density = (u_Atmo.x * 0.0009 + u_Snow.x * 0.005) * u_Sky3.w;
    float falloff = max(u_Atmo.y * 0.012, 1e-4);
    float base = density * exp(-u_UpView.w * falloff);
    float f = abs(rd.y) > 1e-4 ? base * (1.0 - exp(-dist * rd.y * falloff)) / (rd.y * falloff) : base * dist;
    return saturate(1.0 - exp(-max(f, 0.0)));
}

// The strips' glow onto the lit image (blend one, one), as the lighting pass adds it (which then
// leaves it out: c46.w 0). s0 = PS_NeonGlow, s1 = full normal/depth, u_Pass0.x = BorderGlow.
float4 PS_NeonAdd(float2 uv : TEXCOORD0) : COLOR0 {
    float3 glow = tex2Dlod(s0, float4(uv, 0, 0)).rgb;
    glow *= glow * (0.75 * u_Pass0.x * u_Rays.w);
    float z = tex2Dlod(s1, float4(uv, 0, 0)).w;
    float pk = max(glow.r, max(glow.g, glow.b));
    glow *= lerp(0.6, 1.0, smoothstep(0.25, 0.6, (pk - min(glow.r, min(glow.g, glow.b))) / max(pk, 1e-3)));
    float3 v = viewPosition(uv, 1.0);
    float fog = z < SKY_Z ? hazeAmount(viewToWorldDir(normalize(v)), length(v) * z) : 1.0;
    return float4(glow * (1.0 - 0.6 * fog), 0);
}

// CarHeadlights: two spotlights on the car, added to the lit image (blend one, one). s0 = the game's
// image (the surface's colour, for what the light falls on), s1 = full normal/depth. u_Head0..3 (c64..c67).
//   - the surfaces: each lamp lights what is in its cone, by distance and the angle of the surface to it
//   - the haze: 16 samples along the view ray, each in the lamps' cones, scattered toward the eye (the
//     beams show in thick fog and as a faint cone in clear air)
//   - the glare: looking into a lamp (the camera in front of the car) a core and a halo, covered where
//     the lamp's pixel is hidden behind something nearer
// No shadows: the light goes through walls and the car's own body (a lamp inside the cone of a wall
// beside the road lights it); the road and walls ahead are what it is for.
static const float HEAD_SURFACE = 1.2;
static const float HEAD_BEAM = 90.0;
float headSpot(float3 q, float3 lamp) {
    float3 v = q - lamp;
    float d2 = dot(v, v);
    float cone = smoothstep(u_Head0.y, u_Head0.z, dot(v, u_Head3.xyz) * rsqrt(max(d2, 1e-4)));
    // Inverse square past a fifth of the range (so Headlight range moves how far it carries: at 90 m
    // a wall 50 m out still gets about an eighth of the light near the car), a smooth end at the range.
    float r2 = d2 / (u_Head0.w * u_Head0.w);
    float reach = saturate(1.0 - r2 * r2);
    return cone * reach * reach / (1.0 + r2 * 24.0);
}
float headGlare(float3 rd, float3 cam, float3 lamp) {
    float3 w = lamp - cam;
    float dl = length(w);
    float3 wd = w / dl;
    float3 lv = worldToViewDir(w);
    float2 luv = projectToUV(lv);
    // Hidden behind something nearer (the car's own nose is within a metre of the lamp).
    float seen = lv.z > 0.1 && all(luv > 0.0) && all(luv < 1.0) ? saturate(tex2Dlod(s1, float4(luv, 0, 0)).w - lv.z + 1.0) : (lv.z > 0.1 ? 1.0 : 0.0);
    // Strong only in front of the beam, near its axis; a point of light far away: its angle shrinks
    // with the distance (a lamp 1 m wide at 10 m), its brightness falls and is mostly gone past 60-100 m.
    float onAxis = saturate(dot(u_Head3.xyz, -wd));
    float facing = smoothstep(u_Head0.y, 1.0, onAxis);
    facing *= facing;
    float k = max(dl * 0.1, 1.0);
    float x = 1.0 - saturate(dot(rd, wd));
    float fade = lerp(1.0, 0.08, smoothstep(40.0, 100.0, dl)) / (1.0 + dl * dl * 0.0004);
    float glare = exp(-x * 12000.0 * k * k) * 4.0 + 2.0 / pow(1.0 + x * 800.0 * k * k, 1.5);
    return min(glare, 8.0) * facing * seen * fade;
}
float4 PS_Headlights(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float4 nd = tex2Dlod(s1, float4(uv, 0, 0));
    float3 rdView = normalize(viewPosition(uv, 1.0));
    float3 rd = viewToWorldDir(rdView);
    float3 cam = cameraWorld();
    bool sky = nd.w >= SKY_Z;
    float dist = sky ? 1e5 : nd.w / max(rdView.z, 1e-3);
    float3 lampL = u_Head1.xyz, lampR = u_Head2.xyz;
    float3 add = 0;
    if (!sky) {
        float3 world = cam + rd * dist;
        float3 n = viewToWorldDir(nd.xyz);
        float3 colour = min(toLinear(tex2Dlod(s0, float4(uv, 0, 0)).rgb), 1.0);
        float3 albedo = sqrt(colour) * 0.65 + 0.04; // the game's night is dark: its colours, lifted
        // The lamps sit low: a road is lit at a grazing angle, and in a game it should not be black. The angle is taken from lamps 3 m higher.
        float3 raise = float3(0.0, 3.0, 0.0);
        float3 toL = normalize(lampL + raise - world), toR = normalize(lampR + raise - world);
        float lit = headSpot(world, lampL) * (saturate(dot(n, toL)) * 0.7 + 0.3) + headSpot(world, lampR) * (saturate(dot(n, toR)) * 0.7 + 0.3);
        add = albedo * lit * HEAD_SURFACE * float3(1.0, 0.93, 0.8) * u_Head0.x * (1.0 - 0.6 * hazeAmount(rd, dist));
    }
    // The beams: the haze in the cones, forward-scattering toward the lamps.
    float reach = min(dist, u_Head0.w * 1.2);
    float noise = ign(vpos);
    float scatter = 0.0;
    [loop] for (int i = 0; i < 16; i++) {
        float f = (i + noise) / 16.0;
        float t = f * f * reach;
        float3 q = cam + rd * t;
        scatter += (headSpot(q, lampL) + headSpot(q, lampR)) * (f * 2.0 * reach / 16.0);
    }
    float density = (u_Atmo.x * 0.0009 + 0.0008) * u_Sky3.w;
    float phase = henyeyGreenstein(dot(u_Head3.xyz, -rd), 0.7) * 0.9 + 0.02;
    add += scatter * density * phase * HEAD_BEAM * float3(1.0, 0.93, 0.8) * u_Head2.w * u_Head0.x;
    add += (headGlare(rd, cam, lampL) + headGlare(rd, cam, lampR)) * float3(1.0, 0.92, 0.8) * u_Head1.w * u_Head0.x;
    return float4(add, 0);
}

// The strips' glow over frames: s0 = this frame's PS_NeonGlow (point), s1 = the history (rgb its
// glow, a its depth; bilinear), s2 = full normal/depth, u_Pass0.x = history valid. Without the
// game's MSAA a strip 1-2 px high far away is drawn all or nothing per row: as the camera creeps,
// rows of it come and go from one frame to the next, and their glow (BorderGlow, squared in
// PS_NeonAdd, then the bloom and the spill over it) pulsed on the wall below (my test, A01 at
// night). Averaged over about four frames where the history is the same surface (fewer while the
// view moves, none from 8 px a frame). It may only reach as far as this frame's glow next door:
// a row that went this frame still has its neighbour, a strip that went or moved with the car
// leaves no trail.
float4 PS_NeonTemporal(float2 uv : TEXCOORD0) : COLOR0 {
    float3 current = tex2Dlod(s0, float4(uv, 0, 0)).rgb;
    float z = tex2Dlod(s2, float4(uv, 0, 0)).w;
    if (u_Pass0.x < 0.5 || z >= SKY_Z) return float4(current, z);
    float prevZ;
    float2 prevUV = reproject(worldPosition(viewPosition(uv, z)), prevZ);
    if (any(prevUV < 0.0) || any(prevUV > 1.0)) return float4(current, z);
    float4 history = tex2Dlod(s1, float4(prevUV, 0, 0));
    float error = abs(history.a - prevZ) / max(prevZ, 0.1);
    float speed = length((uv - prevUV) * u_Screen.xy);
    // Moving fast, this frame alone: the rows pop while the view is (nearly) still, and a strip
    // 1-2 px high read back from a blurred history kept less and less of its glow.
    float weight = max(lerp(0.28, 1.0, smoothstep(0.04, 0.12, error)), lerp(0.28, 1.0, saturate((speed - 1.0) / 7.0)));
    // The rows next to it and two away (a strip two rows high can go at once).
    float3 lo = current, hi = current;
    [unroll] for (int k = 0; k < 6; k++) {
        float2 o = k < 4 ? neonStep(k) : neonStep(k - 4) * 2.0;
        float3 n = tex2Dlod(s0, float4(uv + o * u_Screen.zw, 0, 0)).rgb;
        lo = min(lo, n);
        hi = max(hi, n);
    }
    float3 margin = (hi - lo) * 0.25 + current * 0.33 + 0.004;
    history.rgb = clamp(history.rgb, max(lo - margin, 0.0), hi + margin);
    // Blended as light (the glow is stored as its root).
    return float4(sqrt(lerp(history.rgb * history.rgb, current * current, weight)), z);
}

// s0 = the game's float image (bilinear), s14 = its added light (bilinear), s1 = full normal/depth.
// out.rgb = the lamps' light as the lighting pass adds it (x the highlight boost, less what the
// haze takes on the way), out.a = what the haze took (luminance): it scatters around the lamp.
float4 PS_LampSource(float2 uv : TEXCOORD0) : COLOR0 {
    float3 sum = 0;
    // Four bilinear taps cover the 4x4 block: a bulb a few pixels wide isn't missed.
    [unroll] for (int j = 0; j < 2; j++) {
        [unroll] for (int i = 0; i < 2; i++) {
            float2 suv = uv + (float2(i, j) * 2.0 - 1.0) * u_Screen.zw;
            float3 cGame = tex2Dlod(s0, float4(suv, 0, 0)).rgb;
            float3 a = max(toLinear(cGame) - toLinear(max(cGame - tex2Dlod(s14, float4(suv, 0, 0)).rgb, 0.0)), 0.0);
            sum += a * lampCore(a);
        }
    }
    float3 added = sum * 0.25 * (1.0 + u_Rays.w * u_Engine.y);
    // The haze once for the block (the pass reads mostly bandwidth: three full-resolution
    // targets). A halo over the sky: the lighting pass doesn't haze it either.
    float z = tex2Dlod(s1, float4(uv, 0, 0)).w;
    float3 v = viewPosition(uv, 1.0);
    float fog = z < SKY_Z ? hazeAmount(viewToWorldDir(normalize(v)), length(v) * z) : 0.0;
    return float4(added * (1.0 - 0.6 * fog), luma(added) * 0.6 * fog);
}

// s0 = the level above, u_Pass0.xy = its texel: the bloom's 13-tap filter, on all four channels.
float4 PS_LampDown(float2 uv : TEXCOORD0) : COLOR0 {
    float2 t = u_Pass0.xy;
    float4 r = (tex2D(s0, uv + t * float2(-1, -1)) + tex2D(s0, uv + t * float2(1, -1)) + tex2D(s0, uv + t * float2(-1, 1)) +
                tex2D(s0, uv + t * float2(1, 1))) * 0.125;
    r += (tex2D(s0, uv + t * float2(-2, -2)) + tex2D(s0, uv + t * float2(2, -2)) + tex2D(s0, uv + t * float2(-2, 2)) +
          tex2D(s0, uv + t * float2(2, 2))) * 0.03125;
    r += (tex2D(s0, uv + t * float2(0, -2)) + tex2D(s0, uv + t * float2(-2, 0)) + tex2D(s0, uv + t * float2(2, 0)) +
          tex2D(s0, uv + t * float2(0, 2))) * 0.0625;
    return r + tex2D(s0, uv) * 0.125;
}

// s0 = the lower level (its sum so far), s1 = this level, u_Pass0.xy = lower texel, u_Pass0.z / w =
// the lower level's weight for the glare (rgb) / the haze (a). A weight near 1 keeps much of the
// light in the wide levels: a long, soft tail instead of a tight glow.
float4 PS_LampUp(float2 uv : TEXCOORD0) : COLOR0 {
    float2 t = u_Pass0.xy;
    float4 s = tex2D(s0, uv + t * float2(-1, -1)) + tex2D(s0, uv + t * float2(1, -1)) + tex2D(s0, uv + t * float2(-1, 1)) +
               tex2D(s0, uv + t * float2(1, 1));
    s += (tex2D(s0, uv + t * float2(0, -1)) + tex2D(s0, uv + t * float2(-1, 0)) + tex2D(s0, uv + t * float2(1, 0)) +
          tex2D(s0, uv + t * float2(0, 1))) * 2.0;
    s += tex2D(s0, uv) * 4.0;
    return tex2D(s1, uv) + s / 16.0 * u_Pass0.zzzw;
}

// ---------------------------------------------------------------------------------
// Auto exposure: average log luminance (1x1) and temporal adaptation.
// ---------------------------------------------------------------------------------
// s0 = small bloom level (HDR), out.r = average log2 luminance
float4 PS_Luminance(float2 uv : TEXCOORD0) : COLOR0 {
    float sum = 0;
    float wsum = 0;
    [loop] for (int y = 0; y < 12; y++) {
        [loop] for (int x = 0; x < 16; x++) {
            float2 suv = float2((x + 0.5) / 16.0, (y + 0.5) / 12.0);
            float l = luma(tex2Dlod(s0, float4(suv, 0, 0)).rgb);
            float2 d = suv - 0.5;
            float w = 1.0 - dot(d, d) * 1.6; // centre-weighted metering
            sum += log2(max(l, 1e-4)) * w;
            wsum += w;
        }
    }
    return float4(sum / wsum, 0, 0, 1);
}

// s0 = current average, s1 = previous adapted, u_Pass0.x = blend factor
float4 PS_Adapt(float2 uv : TEXCOORD0) : COLOR0 {
    float current = tex2Dlod(s0, float4(0.5, 0.5, 0, 0)).r;
    float previous = tex2Dlod(s1, float4(0.5, 0.5, 0, 0)).r;
    if (u_Pass0.y > 0.5 || !(abs(previous) < 100.0)) previous = current;
    return float4(lerp(previous, current, u_Pass0.x), 0, 0, 1);
}

// ---------------------------------------------------------------------------------
// Final: combine, expose, tonemap, grade (full res -> LDR with luma in alpha)
//   s0 = HDR, s1 = bloom (1/2 res), s2 = light shafts (half), s3 = adapted log lum (1x1),
//   s4 = full normal/depth (debug), s5 = AO/shadow (debug), s6 = bloom 1/8 (lens flare)
// ---------------------------------------------------------------------------------
// top: where the shoulder ends, 1 = white; the HDR10 video ends it at its peak (in whites).
float3 shoulderCurve(float3 x, float top) {
    // Linear below the knee (the game's mid-tones stay as they were), then a long
    // exponential shoulder that only reaches white for real light sources.
    const float knee = u_Mat.w > 0.0 ? clamp(u_Mat.w, 0.2, 0.95) : 0.5;
    float3 over = max(x - knee, 0.0);
    // GameHdr: light above the game's white is real, not guessed. A longer shoulder spreads it
    // (1..3 linear) over visible steps instead of pressing it all just under white.
    const float width = u_Clean.y > 0.5 ? 3.0 : 1.7;
    float3 shoulder = knee + (top - knee) * (1.0 - exp(-over / ((top - knee) * width)));
    return x < knee ? x : shoulder;
}
float3 tonemap(float3 x, float top) {
    // Half per channel (bright lights desaturate toward white), half on the brightest
    // channel (keeps the hue of sunlit surfaces and neon instead of bleaching them).
    float peak = max(x.r, max(x.g, x.b));
    float3 hue = x * (shoulderCurve(peak.xxx, top).x / max(peak, 1e-5));
    return lerp(shoulderCurve(x, top), hue, 0.5);
}
float3 tonemap(float3 x) { return tonemap(x, 1.0); }

float3 grade(float3 c) {
    // White balance (simple temperature / tint gains).
    float temp = u_Grade1.y, tnt = u_Grade1.z;
    c *= float3(1.0 + temp * 0.18, 1.0 - tnt * 0.1, 1.0 - temp * 0.18);

    // Contrast around mid grey in log space.
    float3 lc = log2(max(c, 1e-5));
    lc = (lc - log2(0.18)) * u_Grade0.z + log2(0.18);
    c = exp2(lc);

    // Lift / gamma / gain.
    c = c * u_Grade2.z + u_Grade2.x * (1.0 - c);
    c = pow(max(c, 0.0), 1.0 / u_Grade2.y);

    // Vibrance (boosts dull colours more) and saturation.
    float l = luma(c);
    float mx = max(c.r, max(c.g, c.b)), mn = min(c.r, min(c.g, c.b));
    float sat = (mx - mn) / max(mx, 1e-4);
    c = lerp(l.xxx, c, 1.0 + u_Grade1.x * (1.0 - sat));
    c = lerp(l.xxx, c, u_Grade0.w);

    // Split toning: cool shadows, warm highlights.
    float3 coolTint = u_SkyColor.rgb / max(luma(u_SkyColor.rgb), 1e-3);
    float3 warmTint = u_SunColor.rgb / max(luma(u_SunColor.rgb), 1e-3);
    float w = smoothstep(0.0, 0.6, l);
    c *= lerp(float3(1, 1, 1), lerp(coolTint, warmTint, w), u_Grade1.w * 0.25);
    return max(c, 0.0);
}

float3 flareSource(float2 uv) {
    // Only the brightest parts (sun, lamps) produce ghosts, and only far ones: a bright car
    // close in front of the camera would throw a row of copies of itself up the track.
    float3 c = tex2Dlod(s6, float4(uv, 0, 0)).rgb;
    float z = tex2Dlod(s4, float4(uv, 0, 0)).w;
    return max(c - 2.5, 0.0) * smoothstep(25.0, 60.0, z);
}

float3 lensFlare(float2 uv) {
    float3 sum = 0;
    float2 toCenter = 0.5 - uv;
    [unroll] for (int i = 1; i <= 4; i++) {
        float2 g = uv + toCenter * (i * 0.5);
        float fade = pow(saturate(1.0 - length(g - 0.5) / 0.7), 2.0);
        float3 tint = i == 1 ? float3(1.0, 0.7, 0.4) : (i == 2 ? float3(0.45, 0.75, 1.0) : (i == 3 ? float3(0.75, 1.0, 0.55) : float3(1.0, 0.55, 0.85)));
        sum += flareSource(g) * fade * tint * (1.0 / i);
    }
    return sum;
}

float4 PS_Final(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    int debugView = (int)(u_Post.w + 0.5);
    if (debugView == 1) {
        float z = tex2D(s4, uv).w;
        return float4(z >= SKY_Z ? float3(0.4, 0.6, 1.0) : saturate(log2(z) / 10.0).xxx, 1);
    }
    if (debugView == 2) return float4(tex2D(s4, uv).xyz * 0.5 + 0.5, 1);
    if (debugView == 3) return float4(tex2D(s5, uv).rrr, 1);
    if (debugView == 4) return float4(tex2D(s5, uv).ggg, 1);
    if (debugView == 5) return float4(toSRGB(tex2D(s2, uv).rgb), 1);
    if (debugView == 6) return float4(toSRGB(tex2D(s1, uv).rgb), 1);
    if (debugView == 7) return float4(tex2D(s5, uv).bbb, 1);

    // Chromatic aberration toward the screen edges.
    float2 d = uv - 0.5;
    float2 ca = d * dot(d, d) * u_Bloom.w * 0.03;
    float3 c = tex2D(s0, uv).rgb;
    if (u_Bloom.w > 0.0) {
        c.r = tex2D(s0, uv - ca).r;
        c.b = tex2D(s0, uv + ca).b;
    }

    float3 bloom = tex2D(s1, uv).rgb;
    c = lerp(c, bloom, u_Bloom.x);
    // Lamp glare (s10, an eighth of the resolution): some of the light the lighting pass took from
    // the lamps' core (LampGlare, u_Pass1.x with the pyramid's weights), and the light the haze
    // took from them, scattered around them in the air (LampHaze, u_Pass1.y), in their colour.
    [branch] if (u_Pass1.x + u_Pass1.y > 0.0) {
        float4 lamp = tex2D(s10, uv);
        float3 tint = min((lamp.rgb + 1e-5) / (luma(lamp.rgb) + 1e-5), 3.0);
        c += lamp.rgb * u_Pass1.x + tint * lamp.a * u_Pass1.y;
    }

    // Light shafts: light scattered in the air between the camera and what the pixel shows, so they grow
    // with its distance (full on the sky). Added in full everywhere, a low sun behind the stands laid a grey
    // veil and bright bands over the near road and the barriers that moved with the view (my capture 375:
    // the barrier 145 against the game's 102, 111 without the shafts).
    if (u_SunScreen.w > 0.0) {
        float3 rays = tex2D(s2, uv).rgb;
        float viewZ = tex2Dlod(s4, float4(uv, 0, 0)).w;
        float reach = viewZ >= SKY_Z ? 1.0 : 1.0 - exp(-viewZ / 150.0);
        c += rays * u_Rays.x * u_SunScreen.z * 0.3 * reach;
    }
    // Ghosts are only plausible for point-like sources: limit them to the visible sun.
    if (u_Bloom.z * u_SunScreen.z > 0.0) c += lensFlare(uv) * u_Bloom.z * 0.35 * u_SunScreen.z;

    // Exposure: manual EV and (partial) auto exposure toward middle grey.
    float avgLog = tex2D(s3, float2(0.5, 0.5)).r;
    float autoEv = clamp(log2(0.2) - avgLog, -1.5, 0.15) * u_Grade0.y;
    c *= u_Grade0.x * exp2(autoEv);

    c = grade(c);
    // The older games (u_Pass1.z, s8 = the game's image): what the game drew white keeps its colour.
    // TMO's snow is a little cream in the game already (sRGB 214, 205, 199). Their presets push the
    // grade further than on Forever (config: applyLegacyIntensity), and saturation, vibrance (it lifts
    // the dullest colours most), the warm white balance and the warm sun on top of that turned it
    // orange-beige (Vibrant, Golden Hour; my screen 182), the snow in shade too. Bright, nearly grey
    // pixels of the game take half its own tint at the graded brightness, the sunlit ones (the
    // brightest) a fifth of the sun's colour on top: Golden Hour's low sun still warms them a little.
    // Sand, dirt, wood, the light stone of Rally's walls (grey 0.09 against the snow's 0.03; my capture
    // 166) and the sky keep the grade. Two taps between four pixels each: the snow
    // texture's grain alone looked colourful pixel by pixel.
    [branch] if (u_Pass1.z > 0.0) {
        float2 o = u_Screen.zw * 1.5;
        float3 drawn = (tex2Dlod(s8, float4(uv + o, 0, 0)).rgb + tex2Dlod(s8, float4(uv - o, 0, 0)).rgb) * 0.5;
        float top = max(drawn.r, max(drawn.g, drawn.b));
        float grey = (top - min(drawn.r, min(drawn.g, drawn.b))) / max(top, 1e-3);
        // Soft ramps, so that where snow and dirt mix (the game blends them over a few metres) the
        // grade comes back gradually. With grey 0.035..0.08 and brightness 0.35..0.55 the border's
        // pixels (grey 0.02..0.10, brightness 0.69..0.83 on capture 184) flipped between the two:
        // grey blocks in yellow dirt and yellow-orange specks in the snow. Snow (grey up to 0.04,
        // brightness 0.93..0.98) keeps over 90 %; Rally's light stone (grey 0.09) a sixth at most.
        float keep = smoothstep(0.45, 0.85, top) * (1.0 - smoothstep(0.02, 0.11, grey)) * u_Pass1.z;
        if (tex2Dlod(s4, float4(uv, 0, 0)).w >= SKY_Z) keep = 0.0;
        float3 drawnLinear = toLinear(drawn);
        float3 tint = lerp(float3(1, 1, 1), drawnLinear / max(luma(drawnLinear), 1e-4), 0.5);
        float3 sunTint = u_SunColor.rgb / max(luma(u_SunColor.rgb), 1e-3);
        tint *= lerp(float3(1, 1, 1), sunTint, 0.2 * smoothstep(0.6, 0.85, top) * (u_SunView.w > 0.5 ? u_SunWorld.w : 0.0));
        c = lerp(c, luma(c) * tint, keep);
    }
    // u_Pass0.w above 1: the HDR10 video, the curve runs on up to its peak (in the game's whites).
    const bool hdr = u_Pass0.w > 1.0;
    c = tonemap(c, hdr ? u_Pass0.w : 1.0);

    // Vignette.
    float vig = 1.0 - dot(d, d) * u_Grade2.w * 1.6;
    c *= saturate(vig);

    // HDR10: the light above white skips the display steps below (the LUT, the night lamps, the
    // grain work on 0..1) and is added back to the linear result at the end.
    float3 above = max(c - 1.0, 0.0);
    float3 srgb = toSRGB(c - above);
    // A .cube look works on display (sRGB) values, red = x, green = y, blue = z.
    if (u_Lut.x > 0.0) srgb = lerp(srgb, tex3D(s12, saturate(srgb) * u_Lut.y + u_Lut.z).rgb, u_Lut.x);
    // Night maps: what the game drew (nearly) white - lamps and what they light up close by -
    // stays at least that bright. Under a night sky (u_Mat.z) not the game's sky and its water:
    // the sunset clouds and their mirror image came back over the stars (GameSkyClouds keeps
    // them). Not where the depth of field blurs (sharp copies over the bokeh; s9 = focus).
    if (u_Lut.w > 0.0) {
        float z = tex2D(s4, uv).w;
        float3 game = tex2D(s8, uv).rgb;
        float bright = smoothstep(0.78, 0.95, max(game.r, max(game.g, game.b)));
        if (u_Mat.z > 0.5) {
            if (z >= SKY_Z) bright = 0.0;
            if (u_Mat.x > 0.5) bright *= 1.0 - tex2D(s13, uv).b;
        }
        if (u_Mat.y > 0.5) bright *= 1.0 - saturate(abs(circleOfConfusion(z, tex2D(s9, float2(0.5, 0.5)).r)) / (u_Cine.w * u_Screen.y / 1080.0) * 4.0);
        // Floodlit stands, lit roads, white walls (bright all around this pixel) only to
        // u_Pass0.z of the game's white (NightSurfaces; 1 = as before): they burned out whole.
        // Small lights (lamps, neon) always in full.
        if (bright > 0.0 && u_Pass0.z < 0.999) {
            float2 r = 20.0 * u_Screen.y / 1440.0 * u_Screen.zw;
            const float2 ring[8] = {float2(1, 0), float2(0.7071, 0.7071), float2(0, 1), float2(-0.7071, 0.7071),
                                    float2(-1, 0), float2(-0.7071, -0.7071), float2(0, -1), float2(0.7071, -0.7071)};
            float around = 0.0;
            [unroll] for (int k = 0; k < 8; k++) {
                float3 g = tex2D(s8, uv + ring[k] * r).rgb;
                around += smoothstep(0.78, 0.95, max(g.r, max(g.g, g.b)));
            }
            bright *= lerp(u_Pass0.z, 1.0, 1.0 - smoothstep(4.0, 7.0, around));
        }
        srgb = max(srgb, game * bright * u_Lut.w);
    }
    // Film grain + dithering (also hides banding of the 8-bit output).
    float grain = hash12(vpos + frac(u_Proj2.z) * 1000.0) - 0.5;
    float grainAmount = u_Post.x * smoothstep(0.0, 0.45, luma(srgb)) * (1.2 - luma(srgb));
    // u_Pass0.y 1: the video export's float frame (its own dither comes with its 8 or 10 bits).
    srgb += grain * (grainAmount + (1.0 - u_Pass0.y) / 255.0);
    srgb = saturate(srgb);
    // Debug view 8: the game's materials over the image (lamps yellow, cars red, glass cyan,
    // grass green, water blue, light added on top magenta, booster pads half magenta).
    if (debugView == 8 && u_Mat.x > 0.5) {
        float4 m = tex2D(s13, uv);
        float car = step(0.75, m.g), glass = step(0.375, m.g) * (1.0 - car), grassM = step(0.125, m.g) * (1.0 - car - glass);
        float3 tint = m.r * float3(1.0, 0.9, 0.1) + car * float3(1.0, 0.15, 0.15) + glass * float3(0.1, 1.0, 1.0) + grassM * float3(0.2, 1.0, 0.2) +
                      m.b * float3(0.1, 0.3, 1.0) + m.a * float3(1.0, 0.2, 1.0);
        srgb = lerp(srgb, saturate(tint), 0.6 * saturate(m.r + car + glass + grassM + m.b + m.a));
    }
    // HDR10: linear light, 1 = the game's white (PS_ExportLuma makes PQ of it).
    if (hdr) return float4(toLinear(srgb) + above, luma(srgb));
    return float4(srgb, luma(srgb));
}

// ---------------------------------------------------------------------------------
// FXAA 3.11 (quality, ~preset 12) - s0 = LDR with luma in alpha, u_Pass0.xy = texel
// ---------------------------------------------------------------------------------
float4 PS_FXAA(float2 uv : TEXCOORD0) : COLOR0 {
    float2 t = u_Pass0.xy;
    float4 rgbyM = tex2Dlod(s0, float4(uv, 0, 0));
    if (u_Post.z < 0.5) return rgbyM;
    float lumaM = rgbyM.w;
    float lumaS = tex2Dlod(s0, float4(uv + float2(0, t.y), 0, 0)).w;
    float lumaE = tex2Dlod(s0, float4(uv + float2(t.x, 0), 0, 0)).w;
    float lumaN = tex2Dlod(s0, float4(uv - float2(0, t.y), 0, 0)).w;
    float lumaW = tex2Dlod(s0, float4(uv - float2(t.x, 0), 0, 0)).w;
    float maxSM = max(lumaS, lumaM), minSM = min(lumaS, lumaM);
    float maxESM = max(lumaE, maxSM), minESM = min(lumaE, minSM);
    float maxWN = max(lumaN, lumaW), minWN = min(lumaN, lumaW);
    float rangeMax = max(maxWN, maxESM), rangeMin = min(minWN, minESM);
    float range = rangeMax - rangeMin;
    if (range < max(0.0312, rangeMax * 0.125)) return rgbyM;

    float lumaNW = tex2Dlod(s0, float4(uv + float2(-t.x, -t.y), 0, 0)).w;
    float lumaSE = tex2Dlod(s0, float4(uv + float2(t.x, t.y), 0, 0)).w;
    float lumaNE = tex2Dlod(s0, float4(uv + float2(t.x, -t.y), 0, 0)).w;
    float lumaSW = tex2Dlod(s0, float4(uv + float2(-t.x, t.y), 0, 0)).w;
    float lumaNS = lumaN + lumaS, lumaWE = lumaW + lumaE;
    float subpixRcpRange = 1.0 / range;
    float subpixNSWE = lumaNS + lumaWE;
    float edgeHorz1 = -2.0 * lumaM + lumaNS, edgeVert1 = -2.0 * lumaM + lumaWE;
    float lumaNESE = lumaNE + lumaSE, lumaNWNE = lumaNW + lumaNE;
    float edgeHorz2 = -2.0 * lumaE + lumaNESE, edgeVert2 = -2.0 * lumaN + lumaNWNE;
    float lumaNWSW = lumaNW + lumaSW, lumaSWSE = lumaSW + lumaSE;
    float edgeHorz4 = abs(edgeHorz1) * 2.0 + abs(edgeHorz2);
    float edgeVert4 = abs(edgeVert1) * 2.0 + abs(edgeVert2);
    float edgeHorz3 = -2.0 * lumaW + lumaNWSW, edgeVert3 = -2.0 * lumaS + lumaSWSE;
    float edgeHorz = abs(edgeHorz3) + edgeHorz4, edgeVert = abs(edgeVert3) + edgeVert4;
    float subpixNWSWNESE = lumaNWSW + lumaNESE;
    float lengthSign = t.x;
    bool horzSpan = edgeHorz >= edgeVert;
    float subpixA = subpixNSWE * 2.0 + subpixNWSWNESE;
    if (!horzSpan) { lumaN = lumaW; lumaS = lumaE; } else lengthSign = t.y;
    float subpixB = (subpixA * (1.0 / 12.0)) - lumaM;
    float gradientN = lumaN - lumaM, gradientS = lumaS - lumaM;
    float lumaNN = lumaN + lumaM, lumaSS = lumaS + lumaM;
    bool pairN = abs(gradientN) >= abs(gradientS);
    float gradient = max(abs(gradientN), abs(gradientS));
    if (pairN) lengthSign = -lengthSign;
    float subpixC = saturate(abs(subpixB) * subpixRcpRange);
    float2 posB = uv;
    float2 offNP = horzSpan ? float2(t.x, 0) : float2(0, t.y);
    if (!horzSpan) posB.x += lengthSign * 0.5; else posB.y += lengthSign * 0.5;
    float2 posN = posB - offNP, posP = posB + offNP;
    float subpixD = -2.0 * subpixC + 3.0;
    float lumaEndN = tex2Dlod(s0, float4(posN, 0, 0)).w;
    float subpixE = subpixC * subpixC;
    float lumaEndP = tex2Dlod(s0, float4(posP, 0, 0)).w;
    if (!pairN) lumaNN = lumaSS;
    float gradientScaled = gradient * 0.25;
    float lumaMM = lumaM - lumaNN * 0.5;
    float subpixF = subpixD * subpixE;
    bool lumaMLTZero = lumaMM < 0.0;
    lumaEndN -= lumaNN * 0.5;
    lumaEndP -= lumaNN * 0.5;
    bool doneN = abs(lumaEndN) >= gradientScaled, doneP = abs(lumaEndP) >= gradientScaled;
    static const float steps[10] = {1.0, 1.5, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0, 8.0, 8.0};
    [loop] for (int i = 1; i < 10 && !(doneN && doneP); i++) {
        if (!doneN) { posN -= offNP * steps[i]; lumaEndN = tex2Dlod(s0, float4(posN, 0, 0)).w - lumaNN * 0.5; doneN = abs(lumaEndN) >= gradientScaled; }
        if (!doneP) { posP += offNP * steps[i]; lumaEndP = tex2Dlod(s0, float4(posP, 0, 0)).w - lumaNN * 0.5; doneP = abs(lumaEndP) >= gradientScaled; }
    }
    float dstN = horzSpan ? uv.x - posN.x : uv.y - posN.y;
    float dstP = horzSpan ? posP.x - uv.x : posP.y - uv.y;
    bool goodSpanN = (lumaEndN < 0.0) != lumaMLTZero;
    float spanLength = dstP + dstN;
    bool goodSpanP = (lumaEndP < 0.0) != lumaMLTZero;
    float spanLengthRcp = 1.0 / spanLength;
    bool directionN = dstN < dstP;
    float dst = min(dstN, dstP);
    bool goodSpan = directionN ? goodSpanN : goodSpanP;
    float subpixG = subpixF * subpixF;
    float pixelOffset = (dst * (-spanLengthRcp)) + 0.5;
    float subpixH = subpixG * 0.75;
    float pixelOffsetGood = goodSpan ? pixelOffset : 0.0;
    float pixelOffsetSubpix = max(pixelOffsetGood, subpixH);
    if (!horzSpan) uv.x += pixelOffsetSubpix * lengthSign; else uv.y += pixelOffsetSubpix * lengthSign;
    return float4(tex2Dlod(s0, float4(uv, 0, 0)).rgb, lumaM);
}

// ---------------------------------------------------------------------------------
// SMAA 1x (Jimenez et al., MIT licence, shaders/SMAA.hlsl as published), the alternative to
// FXAA on the same image: three passes, u_Pass0 = (1 / width, 1 / height, width, height).
// The quad's vertex shader already moves D3D9's pixel centres onto the texel centres, so the
// texture coordinate is what SMAA's D3D10 path expects; its vertex shader parts (a few mads)
// run here, in the pixel shader, as the pipeline has one vertex shader for all passes.
// ---------------------------------------------------------------------------------
#define SMAA_HLSL_3
#define SMAA_RT_METRICS u_Pass0
#define SMAA_PRESET_ULTRA // threshold 0.05, 32 search steps, diagonals 16, corners: its best quality
#include "SMAA.hlsl"

// s0 = LDR (gamma, as FXAA sees it) -> edges (rg). No edge: discarded, the target is cleared.
float4 PS_SmaaEdges(float2 uv : TEXCOORD0) : COLOR0 {
    float4 offset[3];
    SMAAEdgeDetectionVS(uv, offset);
    return float4(SMAALumaEdgeDetectionPS(uv, offset, s0), 0.0, 0.0);
}

// s0 = edges (bilinear), s1 = area texture (bilinear), s2 = search texture (point).
float4 PS_SmaaWeights(float2 uv : TEXCOORD0) : COLOR0 {
    float2 pixcoord;
    float4 offset[3];
    SMAABlendingWeightCalculationVS(uv, pixcoord, offset);
    return SMAABlendingWeightCalculationPS(uv, pixcoord, offset, s0, s1, s2, 0.0);
}

// s0 = LDR read as sRGB (blended in linear light, written back as sRGB), s1 = blending weights.
float4 PS_SmaaBlend(float2 uv : TEXCOORD0) : COLOR0 {
    float4 offset;
    SMAANeighborhoodBlendingVS(uv, offset);
    return SMAANeighborhoodBlendingPS(uv, offset, s0, s1);
}

// ---------------------------------------------------------------------------------
// AMD FidelityFX CAS (contrast adaptive sharpening) - s0 = LDR, u_Pass0.xy = texel,
// s1 = shelter (1x1, lens drops and flakes dry off under a roof)
// ---------------------------------------------------------------------------------
// Under a roof (s1 = shelter) no new drops or flakes land on the lens and the old ones dry off.
float sheltered() { return tex2Dlod(s1, float4(0.5, 0.5, 0, 0)).r; }

// Rain drops on the lens. Two kinds, like on a real camera in the rain:
//  - small droplets that land, sit still and slowly dry off,
//  - bigger drops that run down the lens, wobbling, with a thin wet trail behind them.
// Water on a lens is clear: it only bends the image behind it (no dark rim, no "bubble").
//   returns uv offset (xy) and a brightness factor (z, ~1)
float3 lensDrops(float2 uv) {
    uv.x += u_LensEye.x;
    float3 r = float3(0, 0, 1);
    float amount = u_Volume.w;
    if (amount <= 0.0) return r;
    amount *= 1.0 - sheltered();
    float aspect = u_Screen.x * u_Screen.w;
    float2 p = float2(uv.x * aspect, uv.y); // square units
    float t = u_Proj2.z;

    // Small droplets, sitting still.
    {
        float scale = 26.0;
        float2 q = p * scale;
        float2 cell = floor(q);
        float h = hash12(cell + 91.7);
        float cycle = t * (0.03 + 0.04 * h) + h * 11.0;
        float life = frac(cycle);
        if (hash12(cell + floor(cycle) * 7.7) < amount * 0.32) {
            float2 centre = (float2(hash12(cell + 1.7), hash12(cell + 4.3)) - 0.5) * 0.5;
            float2 d = frac(q) - 0.5 - centre;
            float ang = atan2(d.y, d.x);
            float radius = lerp(0.12, 0.3, hash12(cell + 8.1)) * smoothstep(0.0, 0.03, life) * (1.0 - smoothstep(0.6, 1.0, life));
            float k = length(d) / max(radius, 1e-4) * (1.0 + 0.12 * sin(ang * 3.0 + h * 20.0));
            if (k < 1.0) {
                float bulge = sqrt(1.0 - k * k); // the drop's dome
                r.xy = -d / scale * float2(1.0 / aspect, 1.0) * 1.4 * bulge;
                r.z = 1.0 + 0.06 * bulge - 0.12 * smoothstep(0.85, 1.0, k);
            }
        }
    }

    // Running drops: one per column at most, sliding down at their own pace.
    {
        float scale = 9.0;
        float col = floor(p.x * scale);
        float h = hash12(float2(col, 17.3));
        float speed = 0.06 + 0.12 * h;
        float cycle = t * speed + h * 5.0;
        if (hash12(float2(col, floor(cycle) * 3.1)) < amount * 0.5) {
            float y = frac(cycle) * 1.4 - 0.2;                 // top to bottom of the screen
            float cx = (col + 0.5 + (h - 0.5) * 0.5) / scale + sin(y * 9.0 + h * 30.0) * 0.006;
            float radius = lerp(0.012, 0.022, frac(h * 7.3));
            float2 d = float2(p.x - cx, p.y - y);
            d.y *= d.y > 0.0 ? 0.8 : 1.3;                       // heavier at the bottom
            float k = length(d) / radius;
            if (k < 1.0) {
                float bulge = sqrt(1.0 - k * k);
                r.xy = -d * float2(1.0 / aspect, 1.0) * 1.8 * bulge;
                r.z = 1.0 + 0.08 * bulge - 0.12 * smoothstep(0.85, 1.0, k);
            } else if (p.y < y && p.y > y - 0.25) {
                // The wet trail it leaves: a thin streak that dries from the top.
                float along = (y - p.y) / 0.25;
                float tx = cx + sin(p.y * 9.0 + h * 30.0) * 0.006 - sin(y * 9.0 + h * 30.0) * 0.006;
                float w = radius * 0.3 * (1.0 - along);
                float trail = smoothstep(w, 0.0, abs(p.x - tx)) * (1.0 - along);
                r.x += (p.x - tx) * trail * 0.6 / aspect;
                r.z *= 1.0 + 0.03 * trail;
            }
        }
    }
    return r;
}

// Snow flakes on the lens: they land, sit out of focus (soft six-armed blurs) and melt away.
// Returns the flake's colour (rgb) and coverage (a).
float4 lensSnow(float2 uv) {
    uv.x += u_LensEye.x;
    float amount = u_Sky3.y;
    if (amount <= 0.0) return 0;
    amount *= 1.0 - sheltered();
    float aspect = u_Screen.x * u_Screen.w;
    float2 p = float2(uv.x * aspect, uv.y);
    float t = u_Proj2.z;
    float4 result = 0;
    [unroll] for (int layer = 0; layer < 2; layer++) {
        float scale = layer == 0 ? 7.0 : 13.0;
        float2 q = p * scale + layer * 17.3;
        float2 cell = floor(q);
        float h = hash12(cell + 23.1 + layer * 5.0);
        float cycle = t * (0.12 + 0.1 * h) + h * 13.0;
        float life = frac(cycle);
        if (hash12(cell + floor(cycle) * 5.3) < amount * (layer == 0 ? 0.06 : 0.1)) {
            float2 centre = (float2(hash12(cell + 2.9), hash12(cell + 6.1)) - 0.5) * 0.5;
            float2 d = frac(q) - 0.5 - centre;
            float ang = atan2(d.y, d.x) + h * 6.0;
            // Melting: shrinks and fades; the arms go first.
            float melt = smoothstep(0.35, 1.0, life);
            float radius = lerp(0.14, 0.3, hash12(cell + 3.3)) * (1.0 - 0.6 * melt);
            float arms = 1.0 + 0.07 * (1.0 - melt) * cos(ang * 6.0);
            float k = length(d) / radius * arms;
            float a = smoothstep(1.0, 0.0, k) * (1.0 - melt) * smoothstep(0.0, 0.02, life) * 0.55;
            result = max(result, float4(0, 0, 0, a));
        }
    }
    // White in daylight, dim at night (it is lit by the scene, not glowing).
    result.rgb = float3(0.9, 0.93, 0.97) * lerp(0.95, 0.3, saturate(u_Sky.y));
    return result;
}

// Sharpen fades with distance: full up to 60 m, none from 250 m and on the sky (s2 = normal/depth, w = view z).
// Far away a pixel holds a whole floodlight row or a roof's edge: sharpened, it stood out in single bright and
// dark pixels, edgy like aliasing (my screen 049); the game's own image is softer there.
static const float SHARPEN_NEAR = 60.0;
static const float SHARPEN_FAR = 250.0;

float4 PS_Sharpen(float2 uv : TEXCOORD0) : COLOR0 {
    float3 drop = lensDrops(uv);
    float4 flake = lensSnow(uv);
    float viewZ = tex2Dlod(s2, float4(uv, 0, 0)).w;
    float near = viewZ >= SKY_Z ? 0.0 : 1.0 - smoothstep(SHARPEN_NEAR, SHARPEN_FAR, viewZ);
    uv += drop.xy;
    float2 t = u_Pass0.xy;
    float3 b = tex2Dlod(s0, float4(uv + float2(0, -t.y), 0, 0)).rgb;
    float3 d = tex2Dlod(s0, float4(uv + float2(-t.x, 0), 0, 0)).rgb;
    float3 e = tex2Dlod(s0, float4(uv, 0, 0)).rgb;
    float3 f = tex2Dlod(s0, float4(uv + float2(t.x, 0), 0, 0)).rgb;
    float3 h = tex2Dlod(s0, float4(uv + float2(0, t.y), 0, 0)).rgb;
    // u_Pass1.x: TAASharpen (0 unless TAA ran this frame).
    if (u_Post.y <= 0.001 && u_Pass1.x <= 0.001) return float4(lerp(e * drop.z, flake.rgb, flake.a), 1);
    float3 mn = min(min(min(d, e), min(f, b)), h);
    float3 mx = max(max(max(d, e), max(f, b)), h);
    float3 amp = saturate(min(mn, 2.0 - mx) / max(mx, 1e-4));
    amp = sqrt(amp);
    float peak = -1.0 / lerp(8.0, 5.0, saturate(u_Post.y));
    float3 w = amp * peak;
    // Edges only: the cross weighs the flattest areas most, and at Sharpen 0.8 it multiplied the
    // final pass's dither (1/255) and the game's texture grain (my screen 186: grain over the
    // pylons, road borders and the track's sides; with MSAA there is no FXAA before it). On capture
    // 186 as in the game the image without sharpening is a little calmer than the game's own (its
    // high frequencies 6.8 against 7.8 on a pylon), the full cross made it 18.4. Faded in between
    // 24/255 and 96/255 of local contrast: outlines, lines and seams sharpen, surfaces stay at the
    // game's grain (8.8).
    // And out again on hard outlines (from 64/255 to 128/255): a column's edge against the grass
    // (or a car against the road) was pushed to the bright end of its cross, the pixel beside it to the
    // dark end - every silhouette got a dotted outline of single bright and dark pixels the game image
    // doesn't have (my screen 244: 158 such pixels in a 160 x 107 crop of a column, 19 now, 10 in the game's
    // image). Sharpening is left for the texture's detail and fine lines.
    float range = max(mx.r - mn.r, max(mx.g - mn.g, mx.b - mn.b));
    w *= smoothstep(24.0 / 255.0, 96.0 / 255.0, range) * (1.0 - smoothstep(64.0 / 255.0, 128.0 / 255.0, range)) * near;
    float3 c = (b * w + d * w + f * w + h * w + e) / (1.0 + 4.0 * w);
    // No ringing: past the cross's darkest and brightest by at most a tenth of its contrast. A thin bright line
    // was pushed above everything around it and stood out as a row of single bright pixels.
    float3 overshoot = (mx - mn) * 0.1;
    c = clamp(c, mn - overshoot, mx + overshoot);
    if (u_Post.y <= 0.001) c = e;
    if (u_Pass1.x > 0.001) {
        // TAA's history is a little blurred over a wider reach than the cross above sees: the 3x3
        // around the pixel (1 2 1 weights), the difference added back, kept between the 3x3's
        // darkest and brightest so edges don't ring.
        float3 a = tex2Dlod(s0, float4(uv + float2(-t.x, -t.y), 0, 0)).rgb;
        float3 g = tex2Dlod(s0, float4(uv + float2(t.x, -t.y), 0, 0)).rgb;
        float3 i = tex2Dlod(s0, float4(uv + float2(-t.x, t.y), 0, 0)).rgb;
        float3 k = tex2Dlod(s0, float4(uv + float2(t.x, t.y), 0, 0)).rgb;
        float3 blur = (e * 4.0 + (b + d + f + h) * 2.0 + a + g + i + k) / 16.0;
        float3 lo = min(mn, min(min(a, g), min(i, k)));
        float3 hi = max(mx, max(max(a, g), max(i, k)));
        // Only this term is kept inside: clamping the sum would cut off the cross's own overshoot.
        c += clamp(e + (e - blur) * (u_Pass1.x * 2.0), lo, hi) - e;
    }
    return float4(lerp(saturate(c * drop.z), flake.rgb, flake.a), 1);
}

// Utility: raw depth (INTZ) -> R32F, used for frame captures.
// u_Pass0.xy = where the copied area starts, u_Pass0.zw = its size (uv of the source)
// Pass: where the game's water material lies (2x1, read back by the CPU). TMUF Island reports no
// sea level: measured here, the sea gets the exact water plane (waves, reflections) like a
// reported one. s0 = full normal/depth, s1 = materials (b water).
// out (left pixel) = sum of the heights, count, lowest, highest
// Right pixel: is there water around the car (WaterSplash)? u_Pass1 = the car's tyres (world x, z) at
// the water's height (y), w 1 = known. 48 points on rings 2.5 - 22 m around it, at that height: those
// the camera sees (nothing in front of them) count, and of them those on the water material. The
// height alone fired the splash on a Stadium dirt road near 8 m (Lasse Stadium Short 03, my screen 199).
// out = points on water, points seen
float4 PS_WaterLevel(float2 uv : TEXCOORD0) : COLOR0 {
    [branch] if (uv.x > 0.5) {
        if (u_Pass1.w < 0.5) return 0;
        float onWater = 0.0, seen = 0.0;
        [loop] for (int ring = 0; ring < 4; ring++) {
            float radius = ring == 0 ? 2.5 : (ring == 1 ? 6.0 : (ring == 2 ? 12.0 : 22.0));
            [loop] for (int k = 0; k < 12; k++) {
                float a = (k + ring * 0.5) * 0.5235988;
                float3 v = worldToViewDir(float3(u_Pass1.x + cos(a) * radius, u_Pass1.y, u_Pass1.z + sin(a) * radius) - cameraWorld());
                if (v.z < 0.3) continue;
                float2 q = projectToUV(v);
                if (any(q < 0.0) || any(q > 1.0)) continue;
                // Seen: nothing in front of it (the ground may lie below it: Stadium's dirt is under the
                // water blocks' height, 7.4 - 7.9 m, and the camera sees through the point to it).
                float zq = tex2Dlod(s0, float4(q, 0, 0)).w;
                if (zq >= SKY_Z || zq < v.z - (0.4 + v.z * 0.01)) continue;
                seen += 1.0;
                onWater += tex2Dlod(s1, float4(q, 0, 0)).b > 0.5 ? 1.0 : 0.0;
            }
        }
        return float4(onWater, seen, 0, 0);
    }
    float sum = 0.0, n = 0.0, lo = 1e6, hi = -1e6;
    [loop] for (int j = 0; j < 16; j++) {
        [loop] for (int i = 0; i < 24; i++) {
            float2 suv = (float2(i, j) + 0.5) / float2(24.0, 16.0);
            if (tex2Dlod(s1, float4(suv, 0, 0)).b < 0.5) continue;
            float4 nd = tex2Dlod(s0, float4(suv, 0, 0));
            if (nd.w > 800.0 || viewToWorldDir(nd.xyz).y < 0.95) continue;
            float y = worldPosition(viewPosition(suv, nd.w)).y;
            sum += y;
            n += 1.0;
            lo = min(lo, y);
            hi = max(hi, y);
        }
    }
    return float4(sum, n, lo, hi);
}

float4 PS_CopyDepth(float2 uv : TEXCOORD0) : COLOR0 {
    return float4(tex2Dlod(s0, float4(u_Pass0.xy + uv * u_Pass0.zw, 0, 0)).r, 0, 0, 1);
}

// The game's image drawn into a float target (GameHdr), cut to 0..1 as the game's own 8-bit
// target would have: s0 = float scene, u_Pass0 = area (xy offset, zw size, in uv). u_Pass1.x 1:
// as it is (the added light, blended one-one into the float scene); u_Pass1.y 1: alpha too (the
// previewer's RenderScale: normals with their distance, the material mask), else 1.
float4 PS_Resolve(float2 uv : TEXCOORD0) : COLOR0 {
    float4 c = tex2Dlod(s0, float4(u_Pass0.xy + uv * u_Pass0.zw, 0, 0));
    return float4(u_Pass1.x > 0.5 ? c.rgb : saturate(c.rgb), u_Pass1.y > 0.5 ? c.a : 1);
}

// ---------------------------------------------------------------------------------
// Temporal anti-aliasing / stabilisation (full res, after FXAA, before sharpening).
// Without TAAJitter it mainly calms flicker (thin lines, AO/shadow noise, specular sparkle);
// camera motion adds sub-pixel samples on its own. With it the projection is jittered.
//   s0 = current (sRGB), s1 = history (rgb, a = view z), s2 = full normal/depth
//   out.rgb = resolved colour, out.a = view z (for the next frame's depth check)
// ---------------------------------------------------------------------------------
float3 toYCoCg(float3 c) { return float3(dot(c, float3(0.25, 0.5, 0.25)), dot(c, float3(0.5, 0.0, -0.5)), dot(c, float3(-0.25, 0.5, -0.25))); }
float3 fromYCoCg(float3 c) { return float3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z); }

// 5-tap Catmull-Rom history fetch (sharper than bilinear, s1 must be filtered).
float3 historyCatmullRom(float2 uv) {
    float2 pos = uv * u_Screen.xy;
    float2 p1 = floor(pos - 0.5) + 0.5;
    float2 f = pos - p1;
    float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    float2 w3 = f * f * (-0.5 + 0.5 * f);
    float2 w12 = w1 + w2;
    float2 t0 = (p1 - 1.0) * u_Screen.zw;
    float2 t3 = (p1 + 2.0) * u_Screen.zw;
    float2 t12 = (p1 + w2 / w12) * u_Screen.zw;
    float3 r = tex2Dlod(s1, float4(t12.x, t0.y, 0, 0)).rgb * (w12.x * w0.y);
    r += tex2Dlod(s1, float4(t0.x, t12.y, 0, 0)).rgb * (w0.x * w12.y);
    r += tex2Dlod(s1, float4(t12.x, t12.y, 0, 0)).rgb * (w12.x * w12.y);
    r += tex2Dlod(s1, float4(t3.x, t12.y, 0, 0)).rgb * (w3.x * w12.y);
    r += tex2Dlod(s1, float4(t12.x, t3.y, 0, 0)).rgb * (w12.x * w3.y);
    float w = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return max(r / w, 0.0);
}

// u_Pass0.xy = this frame's jitter, u_Pass0.zw = the history's jitter (uv shift of the image;
// 0 without jitter). The history is kept unjittered: the current frame is read back shifted.
// u_Pass1.x = 1: the overlay fix (TAAOverlayFix, see the car below), u_Pass1.y = the least share of
// the current frame (TAACrisp, 0 = none), u_Pass1.z = 1: the jittered frame is read as it is (TAARawSamples).
float4 PS_TAA(float2 uv : TEXCOORD0) : COLOR0 {
    // Shifted back by the jitter and read between four pixels (bilinear), the sub-pixel samples
    // of the jittered raster were blurred together again before they were averaged: soft and
    // not much antialiased. Raw: pixel i of this frame goes to pixel i of the history (a sub-pixel
    // off, which the averaging over frames turns into the supersampling), and the history is
    // looked up where the unjittered camera saw the point.
    const bool raw = u_Pass1.z > 0.5;
    float2 cuv = raw ? uv : uv + u_Pass0.xy;
    float3 current = tex2Dlod(s0, float4(cuv, 0, 0)).rgb;
    float z = tex2Dlod(s2, float4(cuv, 0, 0)).w;
    if (u_Temporal.y < 0.5) return float4(current, z);

    float prevZ;
    float2 prevUV = reproject(worldPosition(viewPosition(cuv, min(z, 20000.0))), prevZ) - u_Pass0.zw + (raw ? u_Pass0.xy : 0.0);
    // The player's car moves with the chase camera: reprojected by the camera's motion its
    // history was looked for where the road had been, failed the depth test and the car showed
    // the raw jittered frame while driving (grainy, its half-res reflections in steps; sharp
    // standing still, my test 2026-11-08). A car pixel (the game's car and glass materials, g
    // .5 and 1) takes its history from the same place on screen when the depth there still
    // matches: another car that moves on screen fails that and resets as before. The history
    // holds the image without jitter, so "the same place" is uv (cuv minus this frame's
    // jitter); cuv minus the last frame's jitter moved it by the difference of the two and the
    // car trembled standing still with TAA on (my test).
    bool isCar = false;
    if (u_Mat.x > 0.5 && z < 40.0 && tex2Dlod(s13, float4(cuv, 0, 0)).g > 0.45) {
        isCar = true;
        float2 screenUV = uv;
        float screenZ = tex2Dlod(s1, float4(screenUV, 0, 0)).a;
        if (abs(screenZ - z) < 0.03 * z + 0.05) {
            prevUV = screenUV;
            prevZ = z;
        }
    }
    if (any(prevUV < 0.0) || any(prevUV > 1.0)) return float4(current, z);

    // Neighbourhood statistics of the current frame (variance clipping in YCoCg), 3x3.
    float3 m1 = 0, m2 = 0;
    float yMin = 1e4, yMax = -1e4;
    [unroll] for (int y = -1; y <= 1; y++) {
        [unroll] for (int x = -1; x <= 1; x++) {
            float3 s = toYCoCg(tex2Dlod(s0, float4(cuv + float2(x, y) * u_Screen.zw, 0, 0)).rgb);
            m1 += s;
            m2 += s * s;
            yMin = min(yMin, s.x);
            yMax = max(yMax, s.x);
        }
    }
    m1 /= 9.0;
    m2 /= 9.0;
    float3 sigma = sqrt(max(m2 - m1 * m1, 0.0));
    // Standing still the history is trusted more: the jittered samples and the noise of the
    // effects add up to a calm image (fine grates and reflections stop shimmering). In motion
    // the box gets tight again, against ghosting.
    float speed = length((uv - prevUV) * u_Screen.xy);
    float still = 1.0 - saturate(speed / 3.0);
    float gamma = lerp(1.25, 2.25, still);
    // Digits a mod draws onto the car (CenterSpeed's speed) carry the car's depth and material,
    // so they are car pixels here; around their hard edges the box was wide and the old digits
    // stayed for a second (my test). On the car the box is tight (more reflections' noise is
    // left, the car is a small part of the image).
    const bool overlayFix = isCar && u_Pass1.x > 0.5;
    if (overlayFix) gamma = lerp(1.0, 1.5, still);
    float3 boxMin = m1 - sigma * gamma, boxMax = m1 + sigma * gamma;

    float3 history = toYCoCg(historyCatmullRom(prevUV));
    const float historyY = history.x;
    // Clip towards the box centre.
    float3 centre = (boxMin + boxMax) * 0.5, extent = (boxMax - boxMin) * 0.5 + 1e-4;
    float3 v = history - centre;
    float3 a = abs(v / extent);
    float m = max(a.x, max(a.y, a.z));
    if (m > 1.0) history = centre + v / m;

    float weight = max(lerp(0.1, 0.06, still), u_Pass1.y);
    // Disocclusion and moving objects (the car, opponents): the history must have seen
    // this surface at the depth the reprojection expects.
    float historyZ = tex2Dlod(s1, float4(prevUV, 0, 0)).a;
    if (any(u_Pass0 != 0.0)) {
        // Jitter: the raster moves by up to a pixel from frame to frame, and at every depth
        // edge a pixel's depth flips between the near and the far surface. Checked against the
        // centre alone the history was thrown away there each time: edges, thin masts and stars
        // showed the raw jittered frame and shook. The history passes when its depth lies
        // between the nearest and farthest of the 3x3 around (as far apart as the jitter moves).
        weight = max(lerp(0.1, 0.04, still), u_Pass1.y);
        float zNear = z, zFar = z;
        [unroll] for (int j = 0; j < 9; j++) {
            float zj = tex2Dlod(s2, float4(cuv + float2(j % 3 - 1, j / 3 - 1) * u_Screen.zw, 0, 0)).w;
            zNear = min(zNear, zj);
            zFar = max(zFar, zj);
        }
        float k = prevZ / min(z, 20000.0); // the camera's move along its axis
        float lo = zNear * k, hi = zFar >= SKY_Z ? 1e30 : zFar * k;
        float error = max(max(lo - historyZ, historyZ - hi), 0.0);
        float refZ = clamp(historyZ, lo, hi);
        float near = 1.0 - smoothstep(12.0, 25.0, refZ);
        float reset = max(smoothstep(0.02, 0.08, error / max(refZ, 0.1)), near * smoothstep(0.06, 0.2, error));
        weight = lerp(weight, 1.0, reset);
    } else if (z < SKY_Z) {
        float error = abs(historyZ - prevZ);
        // Close to the camera the car moves with it: the road just behind it lies only a
        // few dm deeper than the car did a frame ago, too little in relative terms - the car
        // was left behind as a see-through trail. Static surfaces reproject to the mm.
        float near = 1.0 - smoothstep(12.0, 25.0, min(historyZ, prevZ));
        float reset = max(smoothstep(0.02, 0.08, error / max(prevZ, 0.1)), near * smoothstep(0.06, 0.2, error));
        weight = lerp(weight, 1.0, reset);
    } else if (historyZ < SKY_Z * 0.5) {
        weight = 1.0; // sky where the history had geometry (the car's roof against the sky)
    }
    // Fast motion: favour the current frame (less smearing).
    weight = max(weight, saturate(speed / 60.0) * 0.4);
    // Water mirrors and refracts what is around it, which moves differently from its surface,
    // and its depth may be the pool floor under it: the history slid there and reset in
    // steps (horizontal stripes, even with the camera almost still).
    if (u_Water.z > 0.5 && z < SKY_Z) {
        float y = worldPosition(viewPosition(cuv, z)).y;
        float level = abs(y - u_Water.x) < abs(y - u_Water.y) ? u_Water.x : u_Water.y;
        float tol = waterTolerance(level); // as waterLevelMatch
        float onWater = saturate(1.0 - (y - level) / tol) * saturate((y - level + 3.0) / 0.3);
        // Standing still (or nearly) the mirror stands still too: there the jittered raster's
        // sub-pixel changes on the waves and the mirror images' edges came through at half
        // strength and trembled (TAAJitter). Less of the current frame then, down to 0.15.
        weight = lerp(weight, max(weight, lerp(0.5, 0.15, still)), onWater);
    }
    // Overlay on the car: where the old and the new brightness differ by more than the 3x3 around
    // the pixel can explain (a sub-pixel shift of an edge stays inside it, a digit that changed
    // does not), the history is of another picture: take the new frame, nearly all of it.
    if (overlayFix) {
        float dY = abs(toYCoCg(current).x - historyY);
        float change = dY / (yMax - yMin + 0.04);
        weight = max(weight, smoothstep(0.6, 1.0, change) * smoothstep(0.1, 0.2, dY) * 0.9);
    }
    // Where another mod's code drew (s4, white; CenterSpeed's digits): this frame only, with a margin
    // of two pixels for what the filtering of the history drags along.
    [branch] if (u_Pass1.w > 0.5) {
        float overlay = 0.0;
        [unroll] for (int k = 0; k < 9; k++) {
            overlay = max(overlay, tex2Dlod(s4, float4(uv + float2(k % 3 - 1, k / 3 - 1) * 2.0 * u_Screen.zw, 0, 0)).r);
        }
        weight = lerp(weight, 1.0, overlay);
    }
    // The neon trail (s3: the HDR image, alpha above 1 where it lies) floats above the road
    // whose depth the reprojection uses: at speed its history came from the wrong place and
    // the line broke up into smeared stripes. This frame only there.
    weight = lerp(weight, 1.0, saturate(tex2Dlod(s3, float4(cuv, 0, 0)).a - 1.0));
    return float4(fromYCoCg(lerp(history, toYCoCg(current), weight)), z);
}

// Plain copy (TAA history -> output when nothing else follows).
float4 PS_Copy(float2 uv : TEXCOORD0) : COLOR0 {
    float3 drop = lensDrops(uv);
    float4 flake = lensSnow(uv);
    return float4(lerp(tex2Dlod(s0, float4(uv + drop.xy, 0, 0)).rgb * drop.z, flake.rgb, flake.a), 1);
}

// ---------------------------------------------------------------------------------
// RenderScale: the game drew its 3D image smaller and every pass above ran at that size; the
// finished image (after TAA, the lens drops and the rain) goes up to the screen's size with
// FSR 1, before the HUD is drawn. In display space (sRGB), the perceptual space AMD's EASU and
// RCAS expect, not linear light. AMD's MIT notice is at easuSample.
// ---------------------------------------------------------------------------------
// EASU: s0 = the small image (point sampled: the filter is its own), u_Pass0 = its w, h, 1/w, 1/h.
float4 PS_FsrEasu(float2 uv : TEXCOORD0) : COLOR0 {
    return float4(easuSample(s0, uv, u_Pass0), 1);
}

// RCAS (robust contrast-adaptive sharpening) at the screen's size: a cross of 5 taps and the
// strongest negative lobe that keeps every channel of the result between the cross's darkest
// and brightest (it never rings past its neighbours), weakened where the cross looks like noise
// (film grain, TAA's left-over flicker). s0 = the EASU image (point), u_Pass0.xy = its texel
// size, u_Pass0.z = sharpness, 2^-stops (1 = AMD's strongest).
float4 PS_FsrRcas(float2 uv : TEXCOORD0) : COLOR0 {
    float2 t = u_Pass0.xy;
    float3 b = tex2Dlod(s0, float4(uv + float2(0, -t.y), 0, 0)).rgb;
    float3 d = tex2Dlod(s0, float4(uv + float2(-t.x, 0), 0, 0)).rgb;
    float3 e = tex2Dlod(s0, float4(uv, 0, 0)).rgb;
    float3 f = tex2Dlod(s0, float4(uv + float2(t.x, 0), 0, 0)).rgb;
    float3 h = tex2Dlod(s0, float4(uv + float2(0, t.y), 0, 0)).rgb;
    // Noise: the centre's distance from the cross's average, against the cross's range (luma x 2).
    float bL = b.b * 0.5 + (b.r * 0.5 + b.g), dL = d.b * 0.5 + (d.r * 0.5 + d.g), eL = e.b * 0.5 + (e.r * 0.5 + e.g);
    float fL = f.b * 0.5 + (f.r * 0.5 + f.g), hL = h.b * 0.5 + (h.r * 0.5 + h.g);
    float range = max(max(max(bL, dL), max(eL, fL)), hL) - min(min(min(bL, dL), min(eL, fL)), hL);
    float nz = saturate(abs(0.25 * (bL + dL + fL + hL) - eL) / max(range, 1e-5));
    nz = 1.0 - 0.5 * nz;
    // The lobe that would push a channel below 0 or above 1 around this pixel, per channel.
    float3 mn4 = min(min(b, d), min(f, h));
    float3 mx4 = max(max(b, d), max(f, h));
    float3 hitMin = min(mn4, e) / max(4.0 * mx4, 1e-5);
    float3 hitMax = (1.0 - max(mx4, e)) / min(4.0 * mn4 - 4.0, -1e-5);
    float3 lobeRGB = max(-hitMin, hitMax);
    // 0.1875 = 1/4 - 1/16: AMD's limit (no more than a cross of -0.1875 around a centre of 1).
    float lobe = max(-0.1875, min(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), 0.0)) * u_Pass0.z * nz;
    return float4((lobe * (b + d + f + h) + e) / (4.0 * lobe + 1.0), 1);
}

// ---------------------------------------------------------------------------------
// Rain particles: drops and splashes are real geometry (pipeline.cpp draws them with its
// own vertex shader), blended additively over the finished image (after TAA).
//   s0 = full normal/depth, s1 = scene colour (sRGB), s2 = sky average (1x1),
//   s3 = neon light (quarter), s4 = adapted exposure (1x1), u_Pass0.x = intensity
//   data.xy = position in the quad, data.z = view z, data.w = fade / splash age
// ---------------------------------------------------------------------------------
float3 rainLight(float2 uv) {
    // A drop is a tiny lens: it shows the sky and, upside down, what's behind it.
    // At night the street lights and neon in it are what makes rain visible.
    float3 sky = tex2Dlod(s2, float4(0.5, 0.5, 0, 0)).rgb;
    float3 behind = toLinear(tex2Dlod(s1, float4(uv + float2(0.0, -0.02), 0, 0)).rgb);
    float3 neon = tex2Dlod(s3, float4(uv, 0, 0)).rgb;
    float peak = max(behind.r, max(behind.g, behind.b));
    float3 light = sky * 0.8 + behind * 0.25 + behind * smoothstep(0.6, 1.0, peak) * u_Rays.w * 0.5 + neon * 4.0 + 0.015;
    // To display space with the frame's exposure (the image is already tonemapped).
    float autoEv = clamp(log2(0.2) - tex2Dlod(s4, float4(0.5, 0.5, 0, 0)).r, -1.5, 0.15) * u_Grade0.y;
    float night = u_Sky.y;
    light *= lerp(1.0, 0.25, night);
    return toSRGB(tonemap(light * u_Grade0.x * exp2(autoEv)));
}

float4 PS_RainDrop(float4 data : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float2 uv = (vpos + 0.5) * u_Screen.zw;
    clip(tex2Dlod(s0, float4(uv, 0, 0)).w - data.z);
    float across = saturate(1.0 - abs(data.x));
    float along = smoothstep(0.0, 0.3, data.y) * smoothstep(1.0, 0.5, data.y);
    return float4(rainLight(uv) * (across * along * data.w * u_Pass0.x), 0);
}

// Spray mist behind the car: soft puffs that thin out as they spread. u_Pass0.x = amount
float4 PS_Spray(float4 data : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float2 uv = (vpos + 0.5) * u_Screen.zw;
    clip(tex2Dlod(s0, float4(uv, 0, 0)).w - (data.z * 0.985 - 0.05));
    float r2 = dot(data.xy, data.xy);
    float puff = saturate(1.0 - r2);
    puff *= puff;
    float a = puff * pow(1.0 - data.w, 2.0) * u_Pass0.x * 0.05; // hundreds overlap: each one is faint
    return float4(rainLight(uv) * a, 0);
}

// Neon trail, one point: where the car is. From the engine when it knows (u_Pass0.y = 1,
// u_Pass1.xyz: where the car is drawn, about the height of the wheel centres), else found in
// the depth buffer below the screen centre (like the spray), lowered to the middle of the tyres.
//   s0 = full normal/depth, u_Pass0.x = time stamp (< 0: a new line starts here)
//   u_Pass0.z = 1: the car's up at the point instead (u_Pass1.xyz, the ring's lower half)
float4 PS_TrailPoint(float2 uv : TEXCOORD0) : COLOR0 {
    if (u_Pass0.z > 0.5) return float4(u_Pass1.xyz, 1.0);
    if (u_Pass0.y > 0.5) return float4(u_Pass1.xyz, u_Pass0.x);
    float z0 = tex2Dlod(s0, float4(0.5, 0.6, 0, 0)).w;
    float z1 = tex2Dlod(s0, float4(0.5, 0.65, 0, 0)).w;
    float z2 = tex2Dlod(s0, float4(0.5, 0.7, 0, 0)).w;
    float z = min(z0, min(z1, z2));
    if (z < 1.5 || z > 16.0) return 0; // no car in front of the camera
    float y = z == z0 ? 0.6 : (z == z1 ? 0.65 : 0.7);
    float3 car = worldPosition(viewPosition(float2(0.5, y), z));
    float3 up = viewToWorldDir(float3(0, 1, 0));
    float3 fwd = viewToWorldDir(float3(0, 0, 1));
    return float4(car - up * 0.5 - fwd * 0.25, u_Pass0.x);
}

// The trail ribbon: a bright core with a soft glow, additive in HDR (it blooms).
//   s0 = full normal/depth, u_Pass0.rgb = colour * strength
float4 PS_Trail(float4 data : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float2 uv = (vpos + 0.5) * u_Screen.zw;
    // Hidden behind the scene, with 0.5 % and 3 cm to spare (the road seen at a grazing angle on
    // slopes comes close to the line's depth; the line itself now lies along the road, see trailVS).
    clip(tex2Dlod(s0, float4(uv, 0, 0)).w - (data.z * 0.995 - 0.03));
    float x = data.x;
    float light = exp(-x * x * 10.0) * 2.5 + exp(-x * x * 2.5) * 0.4;
    // data.w: metres from the car (fresh points): the line comes out behind it.
    light *= data.y * smoothstep(1.6, 2.6, data.w);
    // Alpha: where the trail lies (the HDR image's alpha is 1 elsewhere): TAA takes it from
    // this frame only, see PS_TAA.
    return float4(u_Pass0.rgb * light, saturate(light * 2.0));
}

// Snow flakes: soft discs, stretched into short streaks when they rush past the camera.
// Premultiplied alpha (blended over the image, white on white doesn't glow).
//   data.xy = across (-1..1), along (in radii, 0..len), data.z = view z, data.w = opacity
//   len = streak length in radii
float4 PS_SnowFlake(float4 data : TEXCOORD0, float len : TEXCOORD1, float2 vpos : VPOS) : COLOR0 {
    float2 uv = (vpos + 0.5) * u_Screen.zw;
    clip(tex2Dlod(s0, float4(uv, 0, 0)).w - data.z);
    float along = data.y - clamp(data.y, 0.0, len);
    float r = length(float2(data.x, along));
    float a = smoothstep(1.0, 0.35, r) * data.w * u_Pass0.x;
    // Overcast light from all around, a touch of the sun; lights and neon at night.
    float3 sky = tex2Dlod(s2, float4(0.5, 0.5, 0, 0)).rgb;
    float3 neon = tex2Dlod(s3, float4(uv, 0, 0)).rgb;
    float3 light = luma(sky) * float3(0.95, 0.97, 1.0) * 1.3 + u_SunColor.rgb * u_SunWorld.w * 0.25 + neon * 3.0 + 0.02;
    float autoEv = clamp(log2(0.2) - tex2Dlod(s4, float4(0.5, 0.5, 0, 0)).r, -1.5, 0.15) * u_Grade0.y;
    light *= lerp(1.0, 0.3, u_Sky.y);
    float3 colour = toSRGB(tonemap(light * u_Grade0.x * exp2(autoEv)));
    // Lit by the same light as the snow around it: never darker than what is behind (no grey
    // smudges on a white field), a little brighter on dark surfaces.
    float behind = luma(tex2Dlod(s1, float4(uv, 0, 0)).rgb);
    colour = max(colour, behind * 1.08 + 0.03);
    return float4(colour * a, a);
}

float4 PS_RainSplash(float4 data : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float2 uv = (vpos + 0.5) * u_Screen.zw;
    clip(tex2Dlod(s0, float4(uv, 0, 0)).w - (data.z * 0.985 - 0.05));
    float p = data.w;           // age, 0..1
    float2 q = data.xy;         // x: -1..1 across, y: 0..1 up
    // Crown: a thin wall of water that opens up and rises, then falls apart.
    float h = 0.55 * sin(saturate(p * 2.5) * PI * 0.5) * (1.0 - 0.6 * p);
    float r = 0.2 + 0.55 * sqrt(p);
    float wall = exp(-pow((abs(q.x) - r * (0.7 + 0.3 * q.y / max(h, 0.05))) * 8.0, 2.0));
    wall *= smoothstep(h, h * 0.6, q.y) * saturate(q.y / max(h * 0.3, 0.02));
    // Droplets thrown out on short arcs.
    float drops = 0.0;
    [unroll] for (int k = 0; k < 4; k++) {
        float dx = (k - 1.5) / 1.5;
        float2 pos = float2(dx * (0.25 + 0.7 * p), 3.2 * p * (1.0 - p) * (0.55 + 0.25 * frac(k * 0.618 + 0.3)));
        drops += smoothstep(0.1, 0.03, length((q - pos) * float2(1.0, 1.4)));
    }
    // Flash where the drop hits the ground.
    float hit = exp(-q.y * 14.0 - q.x * q.x * 5.0) * saturate(1.0 - p * 2.5);
    float a = (wall * 0.7 + drops * 0.8 + hit) * (1.0 - p) * u_Pass0.x;
    return float4(rainLight(uv) * a * 0.7, 0);
}

// ---------------------------------------------------------------------------------
// Water splash (WaterSplash): droplets, mist, rings, foam and the car's wake, geometry from
// waterVS (pipeline.cpp), blended over the finished image: premultiplied, so alpha 0 adds.
//   s0 = full normal/depth, s1 = scene colour (sRGB), s2 = sky average (1x1), s3 = neon light,
//   s4 = adapted exposure (1x1), s5 = the water pictures (waterfx.h: r droplet, g foam,
//   b and a the ripple's slope), u_Pass0.x = amount
//   data.xy = position in the quad (-1..1), data.z = view z, data.w = age (0..1)
//   data2.x = kind (0 droplet, 1 mist, 2 ring, 3 foam, 4 wake), data2.y = opacity, data2.zw = random
// ---------------------------------------------------------------------------------
float4 PS_WaterSplash(float4 data : TEXCOORD0, float4 data2 : TEXCOORD1, float2 vpos : VPOS) : COLOR0 {
    float2 uv = (vpos + 0.5) * u_Screen.zw;
    clip(tex2Dlod(s0, float4(uv, 0, 0)).w - (data.z * 0.985 - 0.05));
    float kind = data2.x;
    float2 q = data.xy;
    float r = length(q);
    float3 light = rainLight(uv);
    float amount = data2.y * u_Pass0.x;
    if (kind < 0.5) {
        // A droplet: a lens that mirrors the sky, with a bright spot.
        clip(1.0 - r);
        float d = tex2Dlod(s5, float4(q * 0.5 + 0.5, 0, 0)).r;
        float a = d * amount;
        return float4(light * a * 1.5 + a * 0.05, a * 0.4);
    }
    if (kind < 1.5) {
        // Mist: soft puffs that thin out as they spread.
        float puff = saturate(1.0 - r * r);
        float a = puff * puff * amount * 0.22;
        return float4(light * a * 1.1, a * 0.6);
    }
    if (kind < 2.5) {
        // A ring on the surface: a ridge that spreads and flattens, its far side catching the sky, its near
        // side dark, and a lip of foam on it. The ripple picture bends it so it is no perfect circle.
        float2 w = tex2Dlod(s5, float4(frac(q * 0.8 + data2.zw), 0, 0)).ba * 2.0 - 1.0;
        float rr = r + dot(w, q / max(r, 1e-3)) * 0.035;
        float width = 0.07 + 0.1 * data.w;
        float band = exp(-pow((rr - 0.86) / width, 2.0));
        float side = 0.5 + 0.5 * dot(normalize(q + 1e-4), float2(0.0, -1.0)); // the far side lights up
        float foam = tex2Dlod(s5, float4(frac(q * 1.3 + data2.zw), 0, 0)).g;
        float a = band * amount * smoothstep(0.0, 0.25, r);
        float3 colour = light * (0.45 + 1.1 * side) + light * foam * 0.8;
        return float4(colour * a * 0.7, a * 0.5);
    }
    // Foam (3) and the wake (4): a lace picture that frays away as it ages, soft at its edge.
    float f = tex2Dlod(s5, float4(frac(q * 0.5 + data2.zw), 0, 0)).g;
    float edge = smoothstep(1.0, 0.45, r);
    float erode = data.w * (kind < 3.5 ? 0.7 : 0.55);
    float cover = smoothstep(erode, erode + 0.3, f * edge * 1.25);
    float a = cover * amount;
    float3 colour = light * 1.35 + 0.02;
    return float4(colour * a, a);
}

// ---------------------------------------------------------------------------------
// Clear water (WaterClarity). The game draws its water as an opaque grey texture: nothing
// of the bottom, no depth. This pass runs before the lighting and puts a model of clear water
// into the game's image on the water's pixels (the lighting then shades it like the rest and
// adds the reflection with its Fresnel). What it knows is the surface (the exact plane, the
// waves) and what stands at its edges; the bottom's depth is not in the depth buffer, so it
// is guessed from the distance to the nearest edge: a ring of taps around the point on the
// surface sees the land, a wall or a pier above the water's level, and shallows and foam
// follow from them. Beer-Lambert: light that goes down and comes back up through `depth`
// metres keeps exp(-k depth) of each colour, red going first.
//   s0 = the game's image (sRGB, as the lighting reads it), s1 = full normal/depth, s13 = materials
//   u_Pass0.x = clarity
// ---------------------------------------------------------------------------------
float causticLines(float2 p, float t) {
    float2 q = p;
    float v = 0.0;
    [unroll] for (int i = 0; i < 3; i++) {
        q += 0.55 * float2(sin(q.y * 1.7 + t * 0.8 + i * 1.9), cos(q.x * 1.4 - t * 0.7 + i * 2.7));
        v += 1.0 - abs(sin(q.x * 1.3 + q.y * 0.9 + i));
    }
    return pow(saturate(v * 0.3333), 3.0);
}

// `footprint` = a pixel's length on the surface (m): each octave fades out once its cells are
// under about 3 pixels (the 4 and 9 cm octaves aliased into fine streaks along the view from
// 20 m on), to the octave's mean.
float3 poolFloor(float2 xz, float footprint) {
    float f1 = saturate(1.0 - footprint * 11.0 * 0.5), f2 = saturate(1.0 - footprint * 23.0 * 0.5);
    float v = 0.55 * noise2(xz * 0.9) + 0.3 * noise2(xz * 3.1 + 7.3) + 0.15 * lerp(0.5, noise2(xz * 11.0 + 2.1), f1);
    float3 sand = lerp(float3(0.46, 0.40, 0.30), float3(0.70, 0.63, 0.48), v);
    return sand * (0.8 + 0.4 * lerp(0.5, noise2(xz * 23.0), f2));
}

// The game's water around a pixel (pools), without its fine ripples: the game draws its water with
// a fine normal map, and its brightness and hue carried that pattern into ours (micro waves, my
// screens 312/313). Two rings of four taps (1.2 and 2.6 % of the screen's height), only on water.
float3 gameWaterSoft(float2 uv, float3 game) {
    float3 sum = game * 2.0;
    float n = 2.0;
    float rp = max(6.0, 0.012 * u_Screen.y);
    [unroll] for (int k = 0; k < 8; k++) {
        float a = k * 1.5707963 + (k >= 4 ? 0.7853982 : 0.0);
        float2 q = uv + float2(cos(a), sin(a)) * (k >= 4 ? rp * 2.2 : rp) * u_Screen.zw;
        float w = tex2Dlod(s13, float4(q, 0, 0)).b > 0.5 ? 1.0 : 0.0;
        sum += toLinear(tex2Dlod(s0, float4(q, 0, 0)).rgb) * w;
        n += w;
    }
    return sum / n;
}

// Clear pool water, its light: absorbed per metre (red first: clear in the shallows, blue-green
// deeper) and the water's own blue scattered back. Stadium's pools are 1.7 m deep: at the edge the
// floor's own colour, in the middle a light blue-green, never cyan paint.
static const float3 WATER_ABSORB = float3(0.36, 0.075, 0.045);
static const float3 WATER_SCATTER = float3(0.025, 0.075, 0.11);

float4 PS_ClearWater(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float4 src = tex2Dlod(s0, float4(uv, 0, 0));
    [branch] if (tex2Dlod(s13, float4(uv, 0, 0)).b < 0.5 || u_Water.z < 0.5) return src;
    float4 nd = tex2Dlod(s1, float4(uv, 0, 0));
    float clarity = u_Pass0.x;
    bool pools = u_Water.z > 1.5;
    // The floor under the water (u_Pass0.y): the depth and image from just before the game drew its
    // water (plugin: waterBeforeDraw), so the floor's real depth and colour. Without (TrackMania 2,
    // older captures) the depth is guessed from the edges as before.
    bool floorKnown = u_Pass0.y > 0.5;
    // Far away (230 - 350 m) the edge taps stop (a tap ring of 5 m is a few pixels there, and the
    // depth beside an edge is too coarse to tell land from water): the depth stays the deep
    // average, and the bottom's detail (waves, sand, caustics) gives way to its average. The
    // water keeps its clear tint at any distance, with nothing that switches on or off.
    float reach = saturate((350.0 - nd.w) / 120.0);
    float distant = saturate((nd.w - 150.0) / 250.0);
    float3 rd = viewToWorldDir(normalize(viewPosition(uv, 1.0)));
    float3 cam = cameraWorld();
    float3 world = worldPosition(viewPosition(uv, nd.w));
    float level;
    waterLevelMatch(world, level);
    // The materials already say this is water, so the plane test only has to keep out what
    // stands at its edge (the ground is 1 m higher). It has to allow for the depth's steps:
    // with the plain tolerance (15 - 40 cm) rows of pixels failed it by a few centimetres,
    // and the game's grey water showed through them as pale streaks (20 - 150 m from a camera
    // high above the pool; the reflection pass allows a pixel the same way).
    float allow = 0.5 + nd.w / (abs(u_Proj.y) * u_Screen.y) * 1.5 + depthStepHeight(uv, nd.w) * 2.0;
    float onPlane = 1.0 - smoothstep(allow * 0.7, allow, abs(world.y - level));
    // Far out (where the edge taps stop) only a third of ours: there it has no depth left (the deep
    // average), and the game's water does: its shallows around the islands and its texture. They
    // went under one even colour (my screens 229/230). With the floor known it knows the depth.
    float blend = saturate(clarity * 2.0) * onPlane * lerp(0.3, 1.0, reach);
    // Looking steeply down real water mirrors 2-5 % and shows its floor: the game's water is an opaque
    // milky sheet with fine ripples there (my screen 251). From 10 to 35 degrees down ours takes over
    // whatever Water clarity says (near, where the floor is ours: reach).
    float steep = saturate((-rd.y - 0.17) / 0.4) * reach;
    blend = max(blend, onPlane * steep);
    float3 surf = waterSurface(rd, level, world);
    float dSurf = length(surf - cam);
    blend *= waterNear(dSurf);
    [branch] if (blend <= 0.0 || rd.y > -0.01) return src;
    float t = u_Proj2.z;

    float3 game = toLinear(src.rgb);
    float3 gameSoft = pools ? gameWaterSoft(uv, game) : game;
    // The light on the water is what the game lit its surface with (shadows of the stands stay).
    // In the pools the game's water is mostly its mirror of the bright sky: taken as the light, our clear
    // water came out a milky sheet under the reflections (water9, my captures 336/337); half of it.
    float lit = clamp(luma(gameSoft), 0.02, 1.2) * (pools ? 0.5 : 1.0);

    // Through the surface: refracted by the waves (the same slope the lighting gives them).
    float footprint = nd.w / (abs(u_Proj.y) * 0.5 * u_Screen.y * max(abs(rd.y), 0.05));
    // The bottom seen through the waves wobbles by decimetres: at a few centimetres a pixel that
    // is a pattern of wavy bands (the sand moves with every wave), so the refraction fades with
    // the pixel size (gone at 12 cm, 40 m away from a camera 25 m up) and with distance.
    float2 slope = waveSlope(surf.xz, t, rd, dSurf) * (1.0 - distant) * (1.0 - saturate((footprint - 0.03) / 0.09));
    float3 colour;
    float foam = 0.0;
    float hue = 0.8; // the game's hue kept (below)
    // The copy holds a floor only where the game drew one before its water. Stadium's pools have none
    // (my captures 336-340: nothing under the water, the sky not drawn yet either): there the depth
    // counted as 8 m and the pools turned nearly black. Only a floor below the surface counts.
    float zFloor = floorKnown ? linearDepth(tex2Dlod(s2, float4(uv, 0, 0)).r) : SKY_Z;
    float3 floorW = worldPosition(viewPosition(uv, min(zFloor, 1e4)));
    [branch] if (zFloor < SKY_Z && floorW.y < level - 0.05) {
        // The floor behind the surface: how far the view runs through the water to it, and how deep
        // it lies. Beer-Lambert over both (the light comes down to the floor, then up to the eye).
        float path = max(length(floorW - cam) - dSurf, 0.0);
        float below = clamp(level - floorW.y, 0.0, 8.0);
        // The floor's image moved by the waves, by what the light's bend makes of the path (a quarter
        // of the slope per metre), unless that point is no floor under water (a pillar above it).
        float3 shiftV = worldToViewDir(float3(slope.x, 0.0, slope.y) * (-0.25 * min(path, 4.0)));
        float zs = worldToViewDir(surf - cam).z;
        float2 uvF = uv + shiftV.xy * float2(0.5 * u_Proj.x, -0.5 * u_Proj.y) / max(zs, 0.5);
        if (tex2Dlod(s13, float4(uvF, 0, 0)).b < 0.5 || linearDepth(tex2Dlod(s2, float4(uvF, 0, 0)).r) < zs) uvF = uv;
        float3 floorCol = toLinear(tex2Dlod(s3, float4(uvF, 0, 0)).rgb);
        floorCol *= 1.0 + causticLines(floorW.xz, t) * 0.8 * u_SunWorld.w * exp(-0.3 * below) * (1.0 - distant);
        float3 k = WATER_ABSORB * lerp(1.5, 0.5, clarity);
        float3 through = exp(-k * (path + below));
        colour = floorCol * through + WATER_SCATTER * lit * 2.2 * (1.0 - through.g);
        // Where the water meets the concrete the view runs through no water: the floor's own colour,
        // no hard line (the shore fades over the first 30 cm of water).
        colour = lerp(floorCol, colour, saturate(path / 0.3));
        hue = 0.35;
    } else {
        // The edges: three rings of six taps (0.9, 2.4 and 5.5 m around the point), each tap asks what the
        // camera sees there: something above the water's level but under 5 m is land, a wall or a pier.
        float turn = ign(vpos) * 1.0471976;
        float3 hit = 0;
        [branch] if (reach > 0.0) [unroll] for (int ring = 0; ring < 3; ring++) {
            float radius = ring == 0 ? 0.9 : (ring == 1 ? 2.4 : 5.5);
            float count = 0.0;
            [loop] for (int k = 0; k < 6; k++) {
                float a = turn + (k + ring * 0.5) * 1.0471976;
                float3 qv = worldToViewDir(surf + float3(cos(a), 0.0, sin(a)) * radius - cam);
                if (qv.z < 0.3) continue;
                float2 quv = projectToUV(qv);
                if (any(quv < 0.003) || any(quv > 0.997)) continue;
                float zq = tex2Dlod(s1, float4(quv, 0, 0)).w;
                float yq = worldPosition(viewPosition(quv, zq)).y;
                count += (zq < SKY_Z && yq > level + 0.3 && yq < level + 5.0) ? 1.0 : 0.0;
            }
            hit[ring] = saturate(count / 3.0) * reach; // half the ring on land counts as all of it
        }
        float depth = 2.6 * (1.0 - 0.92 * hit.x) * (1.0 - 0.7 * hit.y) * (1.0 - 0.4 * hit.z) + 0.05;
        float3 refracted = refract(rd, normalize(float3(-slope.x * 0.8, 1.0, -slope.y * 0.8)), 0.752);
        float cosT = max(-refracted.y, 0.25);
        float2 floorXZ = surf.xz + refracted.xz * (depth / cosT);
        float3 k = (pools ? WATER_ABSORB : float3(0.30, 0.06, 0.04)) * lerp(1.5, 0.4, clarity);
        float3 through = exp(-k * 2.0 * depth / cosT);
        // Stadium's pools are concrete, a light grey (sand on the sea's floor).
        float3 bottom = pools ? float3(0.40, 0.40, 0.38) : float3(0.42, 0.37, 0.28);
        [branch] if (distant < 1.0) {
            // Pools: smooth concrete, only its broad shading (the sand's 9 and 4 cm grain drew fine
            // streaks over the pool seen flat, my screen 312).
            float3 sand = pools ? lerp(0.85, 1.05, noise2(floorXZ * 0.4)) * float3(0.42, 0.42, 0.40) : poolFloor(floorXZ, footprint);
            bottom = lerp(sand, bottom, distant);
            bottom *= 1.0 + causticLines(floorXZ, t) * (pools ? 0.8 : 1.6) * u_SunWorld.w * exp(-0.18 * depth) * (1.0 - distant);
        }
        float3 deep = pools ? WATER_SCATTER * 1.6 : float3(0.015, 0.13, 0.16);
        colour = (bottom * through * 1.5 + deep * (1.0 - through.g) * 2.4) * lit * 1.5;

        // Foam where the water meets an edge, and a faint lacy band further out. In the pools only a
        // trace: their walls are smooth concrete and the water stands still.
        float lace = tex2Dlod(s5, float4(frac(surf.xz * 0.45 + float2(t * 0.011, -t * 0.007)), 0, 0)).g;
        foam = saturate(hit.x * (0.55 + 0.7 * lace) + hit.y * 0.25 * lace * lace) * (pools ? 0.25 : 1.0);
        colour = lerp(colour, float3(0.9, 0.95, 1.0) * lit * 1.7, foam * 0.8);
    }

    // Stars in the water under our night sky: a few soft glints held on the surface (3 m cells, one
    // in thirty lit), drifting with the waves and slowly fading in and out (8 to 10 s), none near the
    // camera and few looking down. At least a pixel wide, so they stay put when the camera moves,
    // and dimmer as they get smaller far out. Here and not in the lighting (its slots); the
    // lighting darkens the water for the night (x 0.55 x 0.16), hence the strength. Before: a hash
    // of the mirrored direction in the lighting, every wave a new star, a noise of flashing points
    // near the camera (my screens 203-205).
    [branch] if (u_Sky.x > 0.5 && u_Sky.y > 0.0) {
        float2 gq = (surf.xz + t * float2(0.06, 0.025)) / 3.0;
        float2 gc = floor(gq);
        float gh = hash12(gc);
        float2 gd = (gq - gc - 0.5 - (float2(gh, hash12(gc + 7.1)) - 0.5) * 0.6) * 3.0;
        // A pixel across, stretched along the view as far as a pixel reaches there (a short streak,
        // as a star on a rippled sea).
        float gr = max(0.08, nd.w / (abs(u_Proj.y) * 0.5 * u_Screen.y));
        float2 along = normalize(rd.xz + 1e-5);
        float ga = dot(gd, along) * max(-rd.y, 0.05), gx = dot(gd, float2(-along.y, along.x));
        float twinkle = 0.5 + 0.5 * sin(t * 0.7 + gh * 60.0);
        float flat = 1.0 - saturate(-rd.y * 1.5);
        colour += step(0.97, gh) * exp(-(ga * ga + gx * gx) / (gr * gr)) * (0.08 / gr) * twinkle * twinkle * flat * flat *
                  smoothstep(40.0, 150.0, dSurf) * saturate(u_Sky2.y) * u_Sky.y * 18.0;
    }

    // The game's own hue (its water is a grey blue or green): ours, a clear tropical cyan, read as
    // cyan paint in Stadium's pools (my screens 207-216, 223/224). Our brightness and detail (depth,
    // floor, foam), the game's colour at 80 % (35 % over the real floor: its colour is the floor's).
    // In the pools the game's water without its ripples (gameSoft), also where ours blends out.
    colour = lerp(colour, luma(colour) * gameSoft / max(luma(gameSoft), 1e-4), hue * (1.0 - foam) * (1.0 - 0.45 * steep)); // the game's blue-grey stays (no cyan)
    // Pools a fifth greyer: under the presets' colour grade Stadium's pools still read turquoise.
    if (pools) colour = lerp(luma(colour), colour, 0.8);
    float3 water = toSRGB(lerp(gameSoft, colour, blend));
    return float4(water, src.a);
}

// ---------------------------------------------------------------------------------
// Under the water (the camera below the water's level, WaterClarity): the lit image seen through
// the water. Everything below the surface fades with its distance into the water's own blue-green
// (Beer-Lambert, red first: the floor and walls show for a few tens of metres); looking up, the
// surface from below: the world above inside Snell's window (48.6 degrees around straight up),
// beyond it the surface mirrors the water (total internal reflection), its edge moving with the
// waves. The game draws a grey sheet over the whole screen there (at the near plane, with depth:
// my screen 322); the plugin leaves that sheet out (waterBeforeDraw), so the depth is the scene's.
// Where the sheet is still there (older captures: depth 0.2 m everywhere) its grey picture is
// taken as the brightness of what lies behind it and the window is made from the sky's colour.
//   s0 = lit HDR image (linear), s1 = full normal/depth, s4 = the sky's average (1x1)
//   u_Pass0.x = the water's level (world y), y = 1: a sheet may cover the scene (see above)
// ---------------------------------------------------------------------------------
// Seen from inside, a pool is blue-green: the floor's light gives the water its green.
static const float3 UNDERWATER_TINT = float3(0.16, 0.62, 0.66);

float4 PS_Underwater(float2 uv : TEXCOORD0) : COLOR0 {
    float3 c = tex2Dlod(s0, float4(uv, 0, 0)).rgb;
    float4 nd = tex2Dlod(s1, float4(uv, 0, 0));
    float level = u_Pass0.x;
    float3 cam = cameraWorld();
    float3 rd = viewToWorldDir(normalize(viewPosition(uv, 1.0)));
    float under = max(level - cam.y, 0.0);
    float3 skyA = tex2Dlod(s4, float4(0.5, 0.5, 0, 0)).rgb;
    // The light down here: the sky's and the sun's, through the water above the camera.
    float3 light = skyA + u_SunColor.rgb * u_SunColor.w * saturate(u_SunWorld.y + 0.2) * u_SunWorld.w * 0.4;
    float3 fog = UNDERWATER_TINT * 0.3 * light * exp(-WATER_ABSORB * under);
    fog *= lerp(0.45, 1.3, saturate(rd.y * 0.5 + 0.5)); // brighter looking up, darker down
    float3 k = WATER_ABSORB * 0.8 + 0.02; // a little murk (visibility 30 - 50 m in a pool)
    // Where the view leaves the water: the surface from below, waves on it.
    float tSurf = rd.y > 1e-3 ? under / rd.y : 1e6;
    float3 surfW = cam + rd * min(tSurf, 1e4);
    float2 slope = waveSlope(surfW.xz, u_Proj2.z, rd, min(tSurf, 1e4)) * 2.0;
    float3 n = normalize(float3(-slope.x, 1.0, -slope.y));
    float cosI = saturate(dot(rd, n));
    float sinT2 = 1.7778 * (1.0 - cosI * cosI); // (4/3)^2
    float cosT = sqrt(saturate(1.0 - sinT2));
    // Fresnel from the water's side: 2 % straight up, all of it at the critical angle and beyond (the
    // window's rim a little soft: the waves bend it by more than a pixel).
    float F = max(0.02 + 0.98 * pow(1.0 - cosT, 5.0), smoothstep(0.85, 1.0, sinT2));
    float3 mirrored = fog * 0.9; // the water and the pool seen in the surface
    bool sheet = u_Pass0.y > 0.5 && nd.w < 0.35;
    float3 res;
    [branch] if (!sheet) {
        float dist = nd.w >= SKY_Z ? 1e6 : length(worldPosition(viewPosition(uv, nd.w)) - cam);
        float3 seen = c;
        float path = dist;
        if (dist > tSurf) {
            seen = lerp(c, mirrored, F);
            path = tSurf;
        }
        float3 T = exp(-k * path);
        res = seen * T + fog * (1.0 - T);
    } else {
        // The game's sheet: its picture is its own grey fog over the floor and the lamps. Its brightness
        // stays (the floor's lines, the lamps), the colour becomes the water's.
        float3 tint = UNDERWATER_TINT / luma(UNDERWATER_TINT);
        float lum = luma(c);
        res = lum * lerp(float3(1, 1, 1), tint, 0.75) * 0.9 + max(c - 0.8, 0.0);
        // Looking up: Snell's window with the sky in it, the mirrored water around it.
        float3 T = exp(-k * min(tSurf, 1e3));
        float3 up = lerp(skyA * 1.4, mirrored, F) * T + fog * (1.0 - T);
        res = lerp(res, up + max(c - 0.8, 0.0), saturate(rd.y * 3.0));
    }
    return float4(res, 1.0);
}

// ---------------------------------------------------------------------------------
// Video export (the mod's own frames). Every sample of a video frame (the game's supersamples
// and the sub-frames of its motion blur) is lit as usual and its HDR image added into a float
// sum; the frame's last sample grades the average once. Averaging before the tone curve is
// what a camera does: a lamp streaking past stays a bright streak instead of a grey smear, and
// bloom, exposure and the grade run once a frame instead of once a sample.
// ---------------------------------------------------------------------------------
// s0 = the sum so far (A32B32G32R32F), s1 = this sample (the lit HDR scene); u_Pass0.x its
// weight, u_Pass0.y 1: the first sample of the frame (the sum starts over). Point sampled.
float4 PS_Accumulate(float2 uv : TEXCOORD0) : COLOR0 {
    // A NaN or an endless value from one sample would spoil the whole frame (max() drops NaN).
    float4 s = min(max(tex2Dlod(s1, float4(uv, 0, 0)), 0.0), 60000.0) * u_Pass0.x;
    return u_Pass0.y > 0.5 ? s : tex2Dlod(s0, float4(uv, 0, 0)) + s;
}

// The sum (s0) back into the HDR image the grade reads: times u_Pass0.x (1 / the weights).
float4 PS_AccumResolve(float2 uv : TEXCOORD0) : COLOR0 {
    return tex2Dlod(s0, float4(uv, 0, 0)) * u_Pass0.x;
}

// The finished frame (s0: sRGB values in a float target, bilinear) into the encoder's planes,
// BT.709 studio range: Y (4 pixels per output pixel) and interleaved Cb Cr (2 pairs per output
// pixel, each the average of its 2 x 2 pixels). u_Pass0.xy = 1 / the video's size, zw = where
// the video's top left corner lies in s0 (uv), u_Pass1.xy = how much of s0 the video covers
// (uv; letterbox crops), u_Pass1.z 1: 16-bit unorm target holding P010 codes (value << 6), 0:
// 8-bit A8R8G8B8 holding NV12 bytes, u_Pass1.w the dither (8-bit only). u_Pass1.z above 1:
// HDR10, s0 holds linear light (PS_Final with u_Pass0.w), its 1.0 at u_Pass1.z nits, and the
// planes are PQ in BT.2020 (P010 codes).
static const float3x3 k709To2020 = {0.6274, 0.3293, 0.0433, 0.0691, 0.9195, 0.0114, 0.0164, 0.0880, 0.8956};

// SMPTE ST 2084: light (1 = 10000 nits) to its PQ signal.
float3 pq(float3 light) {
    float3 y = pow(max(light, 0.0), 0.1593017578125);
    return pow((0.8359375 + 18.8515625 * y) / (1.0 + 18.6875 * y), 78.84375);
}

float3 exportRgb(float2 pixel) {
    float2 uv = u_Pass0.zw + pixel * u_Pass0.xy * u_Pass1.xy;
    float3 c = tex2Dlod(s0, float4(uv, 0, 0)).rgb;
    if (u_Pass1.z > 1.5) return pq(mul(k709To2020, max(c, 0.0)) * (u_Pass1.z / 10000.0));
    return saturate(c);
}

// A value (0..1 luma, -0.5..0.5 chroma) as the code the encoder takes. 8 bits: with triangular
// noise of one step, the same in every frame (noise that changes every frame costs the encoder
// bits for nothing; a fixed pattern it predicts), which turns the steps of a dark sky into
// grain instead of bands. 10 bits: rounded, the steps are four times finer.
float exportCode(float v, float range, float offset, float2 p) {
    if (u_Pass1.z > 0.5) return clamp(floor((v * range + offset) * 4.0 + 0.5), 0.0, 1023.0) * (64.0 / 65535.0);
    float dither = (hash12(p) + hash12(p + float2(71.3, 19.7)) - 1.0) * u_Pass1.w;
    return clamp(floor(v * range + offset + dither + 0.5), 0.0, 255.0) / 255.0;
}

// The luma weights: BT.709, or BT.2020 (non-constant luminance) for HDR10.
float3 exportLumaWeights() { return u_Pass1.z > 1.5 ? float3(0.2627, 0.6780, 0.0593) : float3(0.2126, 0.7152, 0.0722); }

float4 PS_ExportLuma(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float2 cell = floor(vpos);
    float4 y;
    const float3 weights = exportLumaWeights();
    [unroll] for (int k = 0; k < 4; k++) {
        float2 p = float2(cell.x * 4.0 + k + 0.5, cell.y + 0.5);
        y[k] = exportCode(dot(exportRgb(p), weights), 219.0, 16.0, p);
    }
    // A8R8G8B8 lies in memory as B G R A, A16B16G16R16 as R G B A.
    return u_Pass1.z > 0.5 ? y : y.zyxw;
}

float4 PS_ExportChroma(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0 {
    float2 cell = floor(vpos);
    float4 c;
    const float3 weights = exportLumaWeights();
    // Cb = (B - Y) / (2 (1 - Kb)), Cr = (R - Y) / (2 (1 - Kr)).
    const float2 scale = 2.0 - 2.0 * weights.br;
    [unroll] for (int k = 0; k < 2; k++) {
        // The middle of the chroma sample's 2 x 2 pixels: the bilinear tap there is their average.
        float2 p = float2(cell.x * 4.0 + k * 2.0 + 1.0, cell.y * 2.0 + 1.0);
        float3 rgb = exportRgb(p);
        float l = dot(rgb, weights);
        c[k * 2] = exportCode((rgb.b - l) / scale.x, 224.0, 128.0, p);
        c[k * 2 + 1] = exportCode((rgb.r - l) / scale.y, 224.0, 128.0, p + float2(37.0, 11.0));
    }
    return u_Pass1.z > 0.5 ? c : c.zyxw;
}
