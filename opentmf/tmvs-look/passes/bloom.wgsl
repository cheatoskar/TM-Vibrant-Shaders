// TMVS bloom pyramid (shaders/tmvs.hlsl karis, PS_BloomDown, PS_BloomUp; src/pipeline.cpp step 7), slot hdr.
// Six levels, each half the size of the one above (targets bd1..bd6 at 1/2 .. 1/64), summed back up
// (bu5..bu1, each level + BloomRadius x the level below). TMVS uses bu1 for the bloom and bd3 (1/8) for the
// lens flare, bd4 (1/16) for the exposure meter.
//
// fs_down_first inputs: cine (the scene)      -> bd1   13 taps, Karis average and the soft threshold
// fs_down       inputs: bd(n)                  -> bd(n+1)
// fs_up         inputs: the level below, bd(n) -> bu(n)
@group(1) @binding(0) var src_tex: texture_2d<f32>;
@group(1) @binding(1) var cur_tex: texture_2d<f32>;

fn luma(c: vec3<f32>) -> f32 {
    return dot(c, vec3<f32>(0.2126, 0.7152, 0.0722));
}

fn karis(a: vec3<f32>, b: vec3<f32>, c: vec3<f32>, d: vec3<f32>) -> vec3<f32> {
    let wa = 1.0 / (1.0 + luma(a));
    let wb = 1.0 / (1.0 + luma(b));
    let wc = 1.0 / (1.0 + luma(c));
    let wd = 1.0 / (1.0 + luma(d));
    return (a * wa + b * wb + c * wc + d * wd) / (wa + wb + wc + wd);
}

fn tap(uv: vec2<f32>, t: vec2<f32>, o: vec2<f32>) -> vec3<f32> {
    return textureSampleLevel(src_tex, samp, uv + t * o, 0.0).rgb;
}

fn down(uv: vec2<f32>, first: bool) -> vec3<f32> {
    let t = 1.0 / vec2<f32>(textureDimensions(src_tex));
    let a = tap(uv, t, vec2<f32>(-2.0, -2.0));
    let b = tap(uv, t, vec2<f32>(0.0, -2.0));
    let c = tap(uv, t, vec2<f32>(2.0, -2.0));
    let d = tap(uv, t, vec2<f32>(-1.0, -1.0));
    let e = tap(uv, t, vec2<f32>(1.0, -1.0));
    let f = tap(uv, t, vec2<f32>(-2.0, 0.0));
    let g = tap(uv, t, vec2<f32>(0.0, 0.0));
    let h = tap(uv, t, vec2<f32>(2.0, 0.0));
    let i = tap(uv, t, vec2<f32>(-1.0, 1.0));
    let j = tap(uv, t, vec2<f32>(1.0, 1.0));
    let k = tap(uv, t, vec2<f32>(-2.0, 2.0));
    let l = tap(uv, t, vec2<f32>(0.0, 2.0));
    let m = tap(uv, t, vec2<f32>(2.0, 2.0));
    if (first) {
        var r = karis(d, e, i, j) * 0.5 + karis(a, b, f, g) * 0.125 + karis(b, c, g, h) * 0.125
            + karis(f, g, k, l) * 0.125 + karis(g, h, l, m) * 0.125;
        // Soft threshold: mostly the bright part, a little of everything.
        let br = max(r.r, max(r.g, r.b));
        var soft = clamp(br - 0.6, 0.0, 0.8);
        soft = soft * soft / (4.0 * 0.4 + 1e-4);
        let contrib = max(soft, br - 1.0) / max(br, 1e-4);
        r *= mix(0.08, 1.0, saturate(contrib));
        return r;
    }
    return (d + e + i + j) * 0.125 + (a + c + k + m) * 0.03125 + (b + f + h + l) * 0.0625 + g * 0.125;
}

@fragment
fn fs_down_first(in: VsOut) -> @location(0) vec4<f32> {
    return vec4<f32>(down(in.uv, true), 1.0);
}

@fragment
fn fs_down(in: VsOut) -> @location(0) vec4<f32> {
    return vec4<f32>(down(in.uv, false), 1.0);
}

// src = the lower (smaller) level, cur = this level.
@fragment
fn fs_up(in: VsOut) -> @location(0) vec4<f32> {
    let t = 1.0 / vec2<f32>(textureDimensions(src_tex));
    let uv = in.uv;
    var s = tap(uv, t, vec2<f32>(-1.0, -1.0)) + tap(uv, t, vec2<f32>(1.0, -1.0))
        + tap(uv, t, vec2<f32>(-1.0, 1.0)) + tap(uv, t, vec2<f32>(1.0, 1.0));
    s += (tap(uv, t, vec2<f32>(0.0, -1.0)) + tap(uv, t, vec2<f32>(-1.0, 0.0))
        + tap(uv, t, vec2<f32>(1.0, 0.0)) + tap(uv, t, vec2<f32>(0.0, 1.0))) * 2.0;
    s += tap(uv, t, vec2<f32>(0.0, 0.0)) * 4.0;
    s /= 16.0;
    return vec4<f32>(textureSampleLevel(cur_tex, samp, uv, 0.0).rgb + s * params.BloomRadius, 1.0);
}
