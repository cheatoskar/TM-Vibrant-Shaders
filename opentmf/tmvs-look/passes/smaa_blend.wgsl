// TMVS SMAA 1x (shaders/tmvs.hlsl:4998-5030: SMAA.hlsl as published, SMAA_HLSL_3, SMAA_PRESET_ULTRA), slot after-scene.
// SMAA: Jorge Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro, Diego Gutierrez, MIT licence,
// https://github.com/iryoku/smaa (THIRD_PARTY_NOTICES.md, "SMAA"). The functions below are shaders/SMAA.hlsl's, line for
// line in WGSL, with the macros of its SMAA_HLSL_3 path (SMAA.hlsl:528-538) and ULTRA's constants (SMAA.hlsl:319-323).
//
// Three passes as TMVS (src/pipeline.cpp:4384-4409), u_Pass0 = SMAA_RT_METRICS = (1/w, 1/h, w, h) = frame.size.zwxy:
//   smaa_edges.wgsl   inputs: display (sRGB values, as FXAA sees them)            -> smaa_edges (rgba8unorm, rg)
//   smaa_weights.wgsl inputs: smaa_edges, texture:smaa_area, texture:smaa_search  -> smaa_weights (rgba8unorm)
//   smaa_blend.wgsl   inputs: aa (the image), smaa_weights                         -> aa_out (rgba8unorm, sRGB values)
// TMVS runs them only when its edge smoothing is SMAA (src/pipeline.cpp:4349-4350: AntiAliasing on, SMAA on); a pack
// pass always runs, so otherwise the edges and the weights are 0 and the blend copies its input.
// Sampling as TMVS binds it (src/pipeline.cpp:513-523, clamp): the edges and the area texture bilinear (the host's
// sampler), the search texture point (s2, bind(..., false): textureLoad here), the colour where SMAA samples it point.
// The blend reads the image as sRGB and writes it back as sRGB (TMVS: D3DSAMP_SRGBTEXTURE + D3DRS_SRGBWRITEENABLE,
// src/pipeline.cpp:4398-4399), so it mixes in linear light: the bilinear fetch of the colour is done by hand on
// decoded texels (a pack texture is not an sRGB view), then encoded again.
// One of three files (smaa_edges.wgsl, smaa_weights.wgsl, smaa_blend.wgsl, the same constants and helpers in each):
// a pass binds exactly its inputs.
@group(1) @binding(0) var tex0: texture_2d<f32>;
@group(1) @binding(1) var tex1: texture_2d<f32>;

const SMAA_THRESHOLD: f32 = 0.05;
const SMAA_MAX_SEARCH_STEPS: f32 = 32.0;
const SMAA_MAX_SEARCH_STEPS_DIAG: f32 = 16.0;
const SMAA_CORNER_ROUNDING_NORM: f32 = 0.25; // SMAA_CORNER_ROUNDING 25 / 100
const SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR: f32 = 2.0;
const SMAA_AREATEX_MAX_DISTANCE: f32 = 16.0;
const SMAA_AREATEX_MAX_DISTANCE_DIAG: f32 = 20.0;
const SMAA_AREATEX_PIXEL_SIZE: vec2<f32> = vec2<f32>(1.0 / 160.0, 1.0 / 560.0);
const SMAA_AREATEX_SUBTEX_SIZE: f32 = 1.0 / 7.0;
const SMAA_SEARCHTEX_SIZE: vec2<f32> = vec2<f32>(66.0, 33.0);
const SMAA_SEARCHTEX_PACKED_SIZE: vec2<f32> = vec2<f32>(64.0, 16.0);

// TMVS' edge smoothing switch: applyAntiAliasing (src/plugin.cpp:6206, settings.h:262-276: FXAA = AntiAliasing >= 1);
// off where MSAA drew the camera's edges (plugin.cpp:6213, frame.mode.y = samples of the host's main pass) and in the
// video export with several samples per frame (plugin.cpp:6292, frame.mode.z); off before TAA with its jitter
// (src/pipeline.cpp:4349, TAANoFXAA: on in TMVS, settings.h:96 and :270; not a pack param).
fn edge_aa() -> bool {
    return params.AntiAliasing >= 1 && params.FXAA != 0 && frame.mode.y < 1.5 && frame.mode.z < 1.5
        && !(params.TAA != 0 && params.TAAJitter != 0);
}

// SMAA when the edge smoothing runs with SMAA chosen (src/pipeline.cpp:4350).
fn smaa_on() -> bool {
    return edge_aa() && params.SMAA != 0;
}

fn rt() -> vec4<f32> {
    return vec4<f32>(frame.size.zw, frame.size.xy);
}

// HLSL round(): halves away from zero (WGSL's round() goes to even).
fn hround(x: f32) -> f32 {
    return sign(x) * floor(abs(x) + 0.5);
}

fn hround2(x: vec2<f32>) -> vec2<f32> {
    return sign(x) * floor(abs(x) + 0.5);
}

fn hround4(x: vec4<f32>) -> vec4<f32> {
    return sign(x) * floor(abs(x) + 0.5);
}

// Point fetch at a texture coordinate (D3D9 point/at-centre bilinear, clamp).
fn tap_point(t: texture_2d<f32>, uv: vec2<f32>) -> vec4<f32> {
    let dims = vec2<i32>(textureDimensions(t));
    let p = clamp(vec2<i32>(floor(uv * vec2<f32>(dims))), vec2<i32>(0), dims - 1);
    return textureLoad(t, p, 0);
}

// ---------------------------------------------------------------------------------------------------------------
// Pass 3: neighbourhood blending (SMAA.hlsl:673-676, 1252-1308). tex0 = the image (sRGB values), tex1 = weights.

fn srgb_decode(c: vec3<f32>) -> vec3<f32> {
    let x = max(c, vec3<f32>(0.0));
    return select(pow((x + 0.055) / 1.055, vec3<f32>(2.4)), x / 12.92, x <= vec3<f32>(0.04045));
}

fn srgb_encode(c: vec3<f32>) -> vec3<f32> {
    let x = saturate(c);
    return select(1.055 * pow(x, vec3<f32>(1.0 / 2.4)) - 0.055, x * 12.92, x <= vec3<f32>(0.0031308));
}

// D3DSAMP_SRGBTEXTURE: each texel decoded, then filtered (bilinear, clamp). Alpha is not decoded.
fn colour_lin(uv: vec2<f32>) -> vec4<f32> {
    let dims = vec2<i32>(textureDimensions(tex0));
    let p = uv * vec2<f32>(dims) - 0.5;
    let i0 = vec2<i32>(floor(p));
    let f = p - floor(p);
    let hi = dims - 1;
    let a = textureLoad(tex0, clamp(i0, vec2<i32>(0), hi), 0);
    let b = textureLoad(tex0, clamp(i0 + vec2<i32>(1, 0), vec2<i32>(0), hi), 0);
    let c = textureLoad(tex0, clamp(i0 + vec2<i32>(0, 1), vec2<i32>(0), hi), 0);
    let d = textureLoad(tex0, clamp(i0 + vec2<i32>(1, 1), vec2<i32>(0), hi), 0);
    let la = vec4<f32>(srgb_decode(a.rgb), a.a);
    let lb = vec4<f32>(srgb_decode(b.rgb), b.a);
    let lc = vec4<f32>(srgb_decode(c.rgb), c.a);
    let ld = vec4<f32>(srgb_decode(d.rgb), d.a);
    return mix(mix(la, lb, f.x), mix(lc, ld, f.x), f.y);
}

@fragment
fn fs_main(in: VsOut) -> @location(0) vec4<f32> {
    let texcoord = in.uv;
    if (!smaa_on()) {
        return tap_point(tex0, texcoord);
    }
    let m = rt();
    let offset = m.xyxy * vec4<f32>(1.0, 0.0, 0.0, 1.0) + texcoord.xyxy;

    // SMAASample of the weights at texel centres: point.
    var a: vec4<f32>;
    a.x = tap_point(tex1, offset.xy).a;
    a.y = tap_point(tex1, offset.zw).g;
    let xz = tap_point(tex1, texcoord).xz;
    a.w = xz.x;
    a.z = xz.y;

    var color: vec4<f32>;
    if (dot(a, vec4<f32>(1.0, 1.0, 1.0, 1.0)) < 1e-5) {
        color = colour_lin(texcoord);
    } else {
        let h = max(a.x, a.z) > max(a.y, a.w);
        var blendingOffset = vec4<f32>(0.0, a.y, 0.0, a.w);
        var blendingWeight = a.yw;
        blendingOffset = select(blendingOffset, vec4<f32>(a.x, 0.0, a.z, 0.0), h);
        blendingWeight = select(blendingWeight, a.xz, h);
        blendingWeight /= dot(blendingWeight, vec2<f32>(1.0, 1.0));
        let blendingCoord = blendingOffset * vec4<f32>(m.xy, -m.xy) + texcoord.xyxy;
        color = blendingWeight.x * colour_lin(blendingCoord.xy);
        color += blendingWeight.y * colour_lin(blendingCoord.zw);
    }
    return vec4<f32>(srgb_encode(color.rgb), color.a);
}
