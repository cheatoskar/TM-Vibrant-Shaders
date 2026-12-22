// TMVS display steps (shaders/tmvs.hlsl PS_Final after the vignette), slot after-scene.
// inputs: scene, lut:<chosen> -> display (rgba8unorm like TMVS' m_ldr, src/pipeline.cpp:299: sRGB values, the colour
// look and the film grain, their luma in alpha as PS_Final writes it for FXAA, shaders/tmvs.hlsl:4910); fxaa.wgsl,
// smaa.wgsl and sharpen.wgsl follow.
@group(1) @binding(0) var src_tex: texture_2d<f32>;
@group(1) @binding(1) var lut_tex: texture_3d<f32>;

fn luma(c: vec3<f32>) -> f32 {
    return dot(c, vec3<f32>(0.2126, 0.7152, 0.0722));
}

// TMVS toSRGB (the same polynomial, so the look and the grain sit where they sit in the mod).
fn to_srgb(c_in: vec3<f32>) -> vec3<f32> {
    let c = max(c_in, vec3<f32>(0.0));
    let s1 = sqrt(c);
    let s2 = sqrt(s1);
    let s3 = sqrt(s2);
    return saturate(0.585122381 * s1 + 0.783140355 * s2 - 0.368262736 * s3);
}

fn hash12(p: vec2<f32>) -> f32 {
    var p3 = fract(vec3<f32>(p.x, p.y, p.x) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

@fragment
fn fs_main(in: VsOut) -> @location(0) vec4<f32> {
    var srgb = to_srgb(textureSampleLevel(src_tex, samp, in.uv, 0.0).rgb);
    // A .cube look works on display values, red = x, green = y, blue = z, at the texel centres.
    if (params.Lut >= 0 && params.LutAmount > 0.0) {
        let n = f32(textureDimensions(lut_tex).x);
        let coord = saturate(srgb) * ((n - 1.0) / n) + 0.5 / n;
        srgb = mix(srgb, textureSampleLevel(lut_tex, samp, coord, 0.0).rgb, params.LutAmount);
    }
    // Film grain and a dither of one step (hides the banding of an 8-bit output).
    let grain = hash12(in.pos.xy + fract(frame.time.x) * 1000.0) - 0.5;
    let l = luma(srgb);
    // Video grain (src/plugin.cpp:6294): in a video whose frames TMVS makes itself (Blend samples in HDR), mode 3.
    var film = params.FilmGrain;
    if (frame.mode.x > 2.5 && frame.mode.x < 3.5 && params.VideoOwnFrames != 0) {
        film *= params.VideoGrain;
    }
    let amount = film * smoothstep(0.0, 0.45, l) * (1.2 - l);
    srgb += grain * (amount + 1.0 / 255.0);
    srgb = saturate(srgb);
    return vec4<f32>(srgb, luma(srgb));
}
