// TMVS contrast-adaptive sharpening (shaders/tmvs.hlsl PS_Sharpen without the lens drops), slot after-scene.
// inputs: aa_out (sRGB values: display.wgsl, then FXAA or SMAA when on, as TMVS' chain Final -> [FXAA | SMAA] ->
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
    if (params.Sharpen <= 0.001) {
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
    return vec4<f32>(srgb_decode(saturate(c)), 1.0);
}
