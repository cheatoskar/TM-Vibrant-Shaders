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
@group(1) @binding(2) var tex2: texture_2d<f32>;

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
// Pass 2: blending weights (SMAA.hlsl:655-668, 831-1247). tex0 = edges, tex1 = area, tex2 = search.

fn edges_lz(uv: vec2<f32>) -> vec4<f32> {
    return textureSampleLevel(tex0, samp, uv, 0.0);
}

fn edges_lz_off(uv: vec2<f32>, off: vec2<f32>) -> vec4<f32> {
    return textureSampleLevel(tex0, samp, uv + off * rt().xy, 0.0);
}

fn decode_diag2(e_in: vec2<f32>) -> vec2<f32> {
    var e = e_in;
    e.x = e.x * abs(5.0 * e.x - 5.0 * 0.75);
    return hround2(e);
}

fn decode_diag4(e_in: vec4<f32>) -> vec4<f32> {
    var e = e_in;
    let rb = e.xz * abs(5.0 * e.xz - 5.0 * 0.75);
    e = vec4<f32>(rb.x, e.y, rb.y, e.w);
    return hround4(e);
}

fn search_diag1(texcoord: vec2<f32>, dir: vec2<f32>, e: ptr<function, vec2<f32>>) -> vec2<f32> {
    var coord = vec4<f32>(texcoord, -1.0, 1.0);
    let t = vec3<f32>(rt().xy, 1.0);
    loop {
        if (!(coord.z < SMAA_MAX_SEARCH_STEPS_DIAG - 1.0 && coord.w > 0.9)) {
            break;
        }
        let xyz = t * vec3<f32>(dir, 1.0) + coord.xyz;
        coord = vec4<f32>(xyz, coord.w);
        *e = edges_lz(coord.xy).rg;
        coord.w = dot(*e, vec2<f32>(0.5, 0.5));
    }
    return coord.zw;
}

fn search_diag2(texcoord: vec2<f32>, dir: vec2<f32>, e: ptr<function, vec2<f32>>) -> vec2<f32> {
    var coord = vec4<f32>(texcoord, -1.0, 1.0);
    coord.x += 0.25 * rt().x;
    let t = vec3<f32>(rt().xy, 1.0);
    loop {
        if (!(coord.z < SMAA_MAX_SEARCH_STEPS_DIAG - 1.0 && coord.w > 0.9)) {
            break;
        }
        let xyz = t * vec3<f32>(dir, 1.0) + coord.xyz;
        coord = vec4<f32>(xyz, coord.w);
        *e = edges_lz(coord.xy).rg;
        *e = decode_diag2(*e);
        coord.w = dot(*e, vec2<f32>(0.5, 0.5));
    }
    return coord.zw;
}

fn area_diag(dist: vec2<f32>, e: vec2<f32>, offset: f32) -> vec2<f32> {
    var texcoord = vec2<f32>(SMAA_AREATEX_MAX_DISTANCE_DIAG, SMAA_AREATEX_MAX_DISTANCE_DIAG) * e + dist;
    texcoord = SMAA_AREATEX_PIXEL_SIZE * texcoord + 0.5 * SMAA_AREATEX_PIXEL_SIZE;
    texcoord.x += 0.5;
    texcoord.y += SMAA_AREATEX_SUBTEX_SIZE * offset;
    // SMAA_AREATEX_SELECT: .ra of TMVS' A8L8 texture = the header's first and second byte = r, g of the PNG.
    return textureSampleLevel(tex1, samp, texcoord, 0.0).rg;
}

fn calculate_diag_weights(texcoord: vec2<f32>, e: vec2<f32>, subsampleIndices: vec4<f32>) -> vec2<f32> {
    var weights = vec2<f32>(0.0, 0.0);
    let m = rt();

    var d = vec4<f32>(0.0);
    var end = vec2<f32>(0.0);
    if (e.r > 0.0) {
        let xz = search_diag1(texcoord, vec2<f32>(-1.0, 1.0), &end);
        d = vec4<f32>(xz.x, d.y, xz.y, d.w);
        d.x += f32(end.y > 0.9);
    } else {
        d = vec4<f32>(0.0, d.y, 0.0, d.w);
    }
    let yw = search_diag1(texcoord, vec2<f32>(1.0, -1.0), &end);
    d = vec4<f32>(d.x, yw.x, d.z, yw.y);

    if (d.x + d.y > 2.0) {
        let coords = vec4<f32>(-d.x + 0.25, d.x, d.y, -d.y - 0.25) * m.xyxy + texcoord.xyxy;
        var c: vec4<f32>;
        let cxy = edges_lz_off(coords.xy, vec2<f32>(-1.0, 0.0)).rg;
        let czw = edges_lz_off(coords.zw, vec2<f32>(1.0, 0.0)).rg;
        let dec = decode_diag4(vec4<f32>(cxy, czw));
        c = vec4<f32>(dec.y, dec.x, dec.w, dec.z); // c.yxwz = decode(c.xyzw)
        var cc = vec2<f32>(2.0, 2.0) * c.xz + c.yw;
        cc = select(cc, vec2<f32>(0.0, 0.0), step(vec2<f32>(0.9), d.zw) != vec2<f32>(0.0));
        weights += area_diag(d.xy, cc, subsampleIndices.z);
    }

    let xz2 = search_diag2(texcoord, vec2<f32>(-1.0, -1.0), &end);
    d = vec4<f32>(xz2.x, d.y, xz2.y, d.w);
    if (edges_lz_off(texcoord, vec2<f32>(1.0, 0.0)).r > 0.0) {
        let yw2 = search_diag2(texcoord, vec2<f32>(1.0, 1.0), &end);
        d = vec4<f32>(d.x, yw2.x, d.z, yw2.y);
        d.y += f32(end.y > 0.9);
    } else {
        d = vec4<f32>(d.x, 0.0, d.z, 0.0);
    }

    if (d.x + d.y > 2.0) {
        let coords = vec4<f32>(-d.x, -d.x, d.y, d.y) * m.xyxy + texcoord.xyxy;
        var c: vec4<f32>;
        c.x = edges_lz_off(coords.xy, vec2<f32>(-1.0, 0.0)).g;
        c.y = edges_lz_off(coords.xy, vec2<f32>(0.0, -1.0)).r;
        let gr = edges_lz_off(coords.zw, vec2<f32>(1.0, 0.0)).gr;
        c.z = gr.x;
        c.w = gr.y;
        var cc = vec2<f32>(2.0, 2.0) * c.xz + c.yw;
        cc = select(cc, vec2<f32>(0.0, 0.0), step(vec2<f32>(0.9), d.zw) != vec2<f32>(0.0));
        weights += area_diag(d.xy, cc, subsampleIndices.w).yx;
    }

    return weights;
}

fn search_length(e: vec2<f32>, offset: f32) -> f32 {
    var scale = SMAA_SEARCHTEX_SIZE * vec2<f32>(0.5, -1.0);
    var bias = SMAA_SEARCHTEX_SIZE * vec2<f32>(offset, 1.0);
    scale += vec2<f32>(-1.0, 1.0);
    bias += vec2<f32>(0.5, -0.5);
    scale *= 1.0 / SMAA_SEARCHTEX_PACKED_SIZE;
    bias *= 1.0 / SMAA_SEARCHTEX_PACKED_SIZE;
    // TMVS binds the search texture point sampled (s2, src/pipeline.cpp:4395).
    return tap_point(tex2, scale * e + bias).r;
}

fn search_x_left(texcoord_in: vec2<f32>, end: f32) -> f32 {
    var texcoord = texcoord_in;
    var e = vec2<f32>(0.0, 1.0);
    loop {
        if (!(texcoord.x > end && e.g > 0.8281 && e.r == 0.0)) {
            break;
        }
        e = edges_lz(texcoord).rg;
        texcoord = -vec2<f32>(2.0, 0.0) * rt().xy + texcoord;
    }
    let offset = -(255.0 / 127.0) * search_length(e, 0.0) + 3.25;
    return rt().x * offset + texcoord.x;
}

fn search_x_right(texcoord_in: vec2<f32>, end: f32) -> f32 {
    var texcoord = texcoord_in;
    var e = vec2<f32>(0.0, 1.0);
    loop {
        if (!(texcoord.x < end && e.g > 0.8281 && e.r == 0.0)) {
            break;
        }
        e = edges_lz(texcoord).rg;
        texcoord = vec2<f32>(2.0, 0.0) * rt().xy + texcoord;
    }
    let offset = -(255.0 / 127.0) * search_length(e, 0.5) + 3.25;
    return -rt().x * offset + texcoord.x;
}

fn search_y_up(texcoord_in: vec2<f32>, end: f32) -> f32 {
    var texcoord = texcoord_in;
    var e = vec2<f32>(1.0, 0.0);
    loop {
        if (!(texcoord.y > end && e.r > 0.8281 && e.g == 0.0)) {
            break;
        }
        e = edges_lz(texcoord).rg;
        texcoord = -vec2<f32>(0.0, 2.0) * rt().xy + texcoord;
    }
    let offset = -(255.0 / 127.0) * search_length(e.gr, 0.0) + 3.25;
    return rt().y * offset + texcoord.y;
}

fn search_y_down(texcoord_in: vec2<f32>, end: f32) -> f32 {
    var texcoord = texcoord_in;
    var e = vec2<f32>(1.0, 0.0);
    loop {
        if (!(texcoord.y < end && e.r > 0.8281 && e.g == 0.0)) {
            break;
        }
        e = edges_lz(texcoord).rg;
        texcoord = vec2<f32>(0.0, 2.0) * rt().xy + texcoord;
    }
    let offset = -(255.0 / 127.0) * search_length(e.gr, 0.5) + 3.25;
    return -rt().y * offset + texcoord.y;
}

fn area(dist: vec2<f32>, e1: f32, e2: f32, offset: f32) -> vec2<f32> {
    var texcoord = vec2<f32>(SMAA_AREATEX_MAX_DISTANCE, SMAA_AREATEX_MAX_DISTANCE) * hround2(4.0 * vec2<f32>(e1, e2)) + dist;
    texcoord = SMAA_AREATEX_PIXEL_SIZE * texcoord + 0.5 * SMAA_AREATEX_PIXEL_SIZE;
    texcoord.y = SMAA_AREATEX_SUBTEX_SIZE * offset + texcoord.y;
    return textureSampleLevel(tex1, samp, texcoord, 0.0).rg;
}

fn detect_horizontal_corner(weights: vec2<f32>, texcoord: vec4<f32>, d: vec2<f32>) -> vec2<f32> {
    let leftRight = step(d.xy, d.yx);
    var rounding = (1.0 - SMAA_CORNER_ROUNDING_NORM) * leftRight;
    rounding /= leftRight.x + leftRight.y;
    var factor = vec2<f32>(1.0, 1.0);
    factor.x -= rounding.x * edges_lz_off(texcoord.xy, vec2<f32>(0.0, 1.0)).r;
    factor.x -= rounding.y * edges_lz_off(texcoord.zw, vec2<f32>(1.0, 1.0)).r;
    factor.y -= rounding.x * edges_lz_off(texcoord.xy, vec2<f32>(0.0, -2.0)).r;
    factor.y -= rounding.y * edges_lz_off(texcoord.zw, vec2<f32>(1.0, -2.0)).r;
    return weights * saturate(factor);
}

fn detect_vertical_corner(weights: vec2<f32>, texcoord: vec4<f32>, d: vec2<f32>) -> vec2<f32> {
    let leftRight = step(d.xy, d.yx);
    var rounding = (1.0 - SMAA_CORNER_ROUNDING_NORM) * leftRight;
    rounding /= leftRight.x + leftRight.y;
    var factor = vec2<f32>(1.0, 1.0);
    factor.x -= rounding.x * edges_lz_off(texcoord.xy, vec2<f32>(1.0, 0.0)).g;
    factor.x -= rounding.y * edges_lz_off(texcoord.zw, vec2<f32>(1.0, 1.0)).g;
    factor.y -= rounding.x * edges_lz_off(texcoord.xy, vec2<f32>(-2.0, 0.0)).g;
    factor.y -= rounding.y * edges_lz_off(texcoord.zw, vec2<f32>(-2.0, 1.0)).g;
    return weights * saturate(factor);
}

@fragment
fn fs_main(in: VsOut) -> @location(0) vec4<f32> {
    if (!smaa_on()) {
        return vec4<f32>(0.0);
    }
    let texcoord = in.uv;
    let m = rt();
    // SMAABlendingWeightCalculationVS (TMVS runs it in the pixel shader, shaders/tmvs.hlsl:5018-5023).
    let pixcoord = texcoord * m.zw;
    let offset0 = m.xyxy * vec4<f32>(-0.25, -0.125, 1.25, -0.125) + texcoord.xyxy;
    let offset1 = m.xyxy * vec4<f32>(-0.125, -0.25, -0.125, 1.25) + texcoord.xyxy;
    let offset2 = m.xxyy * (vec4<f32>(-2.0, 2.0, -2.0, 2.0) * SMAA_MAX_SEARCH_STEPS) + vec4<f32>(offset0.xz, offset1.yw);
    let subsampleIndices = vec4<f32>(0.0); // SMAA 1x (tmvs.hlsl:5022)

    var weights = vec4<f32>(0.0, 0.0, 0.0, 0.0);
    var e = edges_lz(texcoord).rg; // SMAASample (tex2D); one mip level

    if (e.g > 0.0) {
        let diag = calculate_diag_weights(texcoord, e, subsampleIndices);
        weights = vec4<f32>(diag, weights.zw);

        if (weights.r == -weights.g) {
            var d: vec2<f32>;
            var coords: vec3<f32>;
            coords.x = search_x_left(offset0.xy, offset2.x);
            coords.y = offset1.y;
            d.x = coords.x;
            let e1 = edges_lz(coords.xy).r;
            coords.z = search_x_right(offset0.zw, offset2.y);
            d.y = coords.z;
            d = abs(hround2(m.zz * d + -pixcoord.xx));
            let sqrt_d = sqrt(d);
            let e2 = edges_lz_off(coords.zy, vec2<f32>(1.0, 0.0)).r;
            var rg = area(sqrt_d, e1, e2, subsampleIndices.y);
            coords.y = texcoord.y;
            rg = detect_horizontal_corner(rg, coords.xyzy, d);
            weights = vec4<f32>(rg, weights.zw);
        } else {
            e.r = 0.0;
        }
    }

    if (e.r > 0.0) {
        var d: vec2<f32>;
        var coords: vec3<f32>;
        coords.y = search_y_up(offset1.xy, offset2.z);
        coords.x = offset0.x;
        d.x = coords.y;
        let e1 = edges_lz(coords.xy).g;
        coords.z = search_y_down(offset1.zw, offset2.w);
        d.y = coords.z;
        d = abs(hround2(m.ww * d + -pixcoord.yy));
        let sqrt_d = sqrt(d);
        let e2 = edges_lz_off(coords.xz, vec2<f32>(0.0, 1.0)).g;
        var ba = area(sqrt_d, e1, e2, subsampleIndices.x);
        coords.x = texcoord.x;
        ba = detect_vertical_corner(ba, coords.xyxz, d);
        weights = vec4<f32>(weights.xy, ba);
    }

    return weights;
}

