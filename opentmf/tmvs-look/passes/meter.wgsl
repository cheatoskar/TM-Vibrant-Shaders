// TMVS auto exposure meter (shaders/tmvs.hlsl PS_Luminance), slot hdr.
// inputs: bd4 (the bloom pyramid at 1/16) -> meter (r32float, a tiny target: every pixel holds the same value)
// out.r = centre-weighted average of log2 luminance over a 16 x 12 grid.
//
// Difference to TMVS: TMVS eases the measured value over frames (PS_Adapt, 1 - exp(-dt * 1.6)); packs keep
// nothing between frames, so the exposure follows the scene at once (see tmvs-needs.md).
@group(1) @binding(0) var level_tex: texture_2d<f32>;

fn luma(c: vec3<f32>) -> f32 {
    return dot(c, vec3<f32>(0.2126, 0.7152, 0.0722));
}

@fragment
fn fs_main(in: VsOut) -> @location(0) vec4<f32> {
    var sum = 0.0;
    var wsum = 0.0;
    for (var y = 0; y < 12; y++) {
        for (var x = 0; x < 16; x++) {
            let suv = vec2<f32>((f32(x) + 0.5) / 16.0, (f32(y) + 0.5) / 12.0);
            let l = luma(textureSampleLevel(level_tex, samp, suv, 0.0).rgb);
            let d = suv - 0.5;
            let w = 1.0 - dot(d, d) * 1.6;
            sum += log2(max(l, 1e-4)) * w;
            wsum += w;
        }
    }
    return vec4<f32>(sum / wsum, 0.0, 0.0, 1.0);
}
