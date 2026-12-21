// TMVS contrast-adaptive sharpening (shaders/tmvs.hlsl PS_Sharpen without the lens drops), slot after-scene.
// inputs: taa_out (sRGB values: display.wgsl, then FXAA or SMAA when on, then the host's TAA step when tmvs.TAA is on;
// with TAA off the host lets this pass read aa_out under that name. TMVS' chain Final -> [FXAA | SMAA] -> [TAA] ->
// Sharpen, src/pipeline.cpp:4356), depth -> scene (linear light: the host's sRGB view encodes it
// back to the same values). Full up to 60 m, none from 250 m and on the sky.
@group(1) @binding(0) var src_tex: texture_2d<f32>;
@group(1) @binding(1) var depth_tex: texture_2d<f32>;

const SKY_Z: f32 = 60000.0;
const SHARPEN_NEAR: f32 = 60.0;
const SHARPEN_FAR: f32 = 250.0;

fn srgb_decode(c: vec3<f32>) -> vec3<f32> {
    let x = max(c, vec3<f32>(0.0));
    return select(pow((x + 0.055) / 1.055, vec3<f32>(2.4)), x / 12.92, x <= vec3<f32>(0.04045));
}

fn tap(uv: vec2<f32>) -> vec3<f32> {
    return textureSampleLevel(src_tex, samp, uv, 0.0).rgb;
}

@fragment
fn fs_main(in: VsOut) -> @location(0) vec4<f32> {
    let uv = in.uv;
    let t = frame.size.zw;
    let e = tap(uv);
    // TAASharpen (u_Pass1.x, shaders/tmvs.hlsl:5162): with TAA the pass also runs at Sharpen 0 (src/pipeline.cpp:4352-4355,
    // 4450: taaSharpen = TAA ran && TAASharpen > 0.001). The host runs its TAA step exactly while tmvs.TAA is on.
    let taa_sharpen = select(0.0, params.TAASharpen, params.TAA != 0 && params.TAASharpen > 0.001);
    if (params.Sharpen <= 0.001 && taa_sharpen <= 0.001) {
        return vec4<f32>(srgb_decode(e), 1.0);
    }
    let dims = vec2<i32>(textureDimensions(depth_tex));
    let d = textureLoad(depth_tex, clamp(vec2<i32>(uv * vec2<f32>(dims)), vec2<i32>(0), dims - 1), 0).r;
    let view_z = select(min(linear_depth(d), SKY_Z), SKY_Z, d <= 0.0);
    let near = select(1.0 - smoothstep(SHARPEN_NEAR, SHARPEN_FAR, view_z), 0.0, view_z >= SKY_Z);
    let b = tap(uv + vec2<f32>(0.0, -t.y));
    let dd = tap(uv + vec2<f32>(-t.x, 0.0));
    let f = tap(uv + vec2<f32>(t.x, 0.0));
    let h = tap(uv + vec2<f32>(0.0, t.y));
    let mn = min(min(min(dd, e), min(f, b)), h);
    let mx = max(max(max(dd, e), max(f, b)), h);
    let amp = sqrt(saturate(min(mn, 2.0 - mx) / max(mx, vec3<f32>(1e-4))));
    let peak = -1.0 / mix(8.0, 5.0, saturate(params.Sharpen));
    var w = amp * peak;
    // Edges only, and not the hard outlines (no dotted silhouettes), never far away or on the sky.
    let range = max(mx.r - mn.r, max(mx.g - mn.g, mx.b - mn.b));
    w *= smoothstep(24.0 / 255.0, 96.0 / 255.0, range) * (1.0 - smoothstep(64.0 / 255.0, 128.0 / 255.0, range)) * near;
    var c = (b * w + dd * w + f * w + h * w + e) / (1.0 + 4.0 * w);
    // No ringing: at most a tenth of the cross's contrast past its darkest and brightest.
    let overshoot = (mx - mn) * 0.1;
    c = clamp(c, mn - overshoot, mx + overshoot);
    if (params.Sharpen <= 0.001) {
        c = e;
    }
    if (taa_sharpen > 0.001) {
        // TAA's history is a little blurred over a wider reach than the cross above sees: the 3x3 around the pixel
        // (1 2 1 weights), the difference added back, kept between the 3x3's darkest and brightest (tmvs.hlsl:5188-5202).
        let a = tap(uv + vec2<f32>(-t.x, -t.y));
        let g = tap(uv + vec2<f32>(t.x, -t.y));
        let i = tap(uv + vec2<f32>(-t.x, t.y));
        let k = tap(uv + vec2<f32>(t.x, t.y));
        let blur = (e * 4.0 + (b + dd + f + h) * 2.0 + a + g + i + k) / 16.0;
        let lo = min(mn, min(min(a, g), min(i, k)));
        let hi = max(mx, max(max(a, g), max(i, k)));
        c += clamp(e + (e - blur) * (taa_sharpen * 2.0), lo, hi) - e;
    }
    return vec4<f32>(srgb_decode(saturate(c)), 1.0);
}
