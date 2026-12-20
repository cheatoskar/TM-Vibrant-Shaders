// TMVS auto exposure (shaders/tmvs.hlsl PS_Luminance and PS_Adapt), slot hdr.
// inputs: bd4 (the bloom pyramid at 1/16), adapted (persistent, the value of the last frame) -> adapt_next
// (a tiny r32float target: every pixel holds the same value; store.wgsl copies it into `adapted`).
//
// PS_Luminance: out = centre-weighted average of log2 luminance over a 16 x 12 grid.
// PS_Adapt: lerp(previous, current, 1 - exp(-dt * 1.6)) (src/pipeline.cpp:4275), the first value is taken as it is.
//
// A pack keeps one 1x1 r32float target between frames and that one starts as 0 (spec 8.3, `persistent`), so the
// stored value is the average log luminance plus 200: 0 means "nothing stored yet" (TMVS: the reset flag and
// "!(abs(previous) < 100)"). final.wgsl takes the 200 off again. A float32 holds 200 + x to 1.5e-5.
@group(1) @binding(0) var level_tex: texture_2d<f32>;
@group(1) @binding(1) var adapted_tex: texture_2d<f32>;

const STORED_OFFSET: f32 = 200.0;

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
    let current = sum / wsum;
    var previous = textureLoad(adapted_tex, vec2<i32>(0, 0), 0).r - STORED_OFFSET;
    if (!(abs(previous) < 100.0)) {
        previous = current;
    }
    let adapted = mix(previous, current, 1.0 - exp(-frame.time.y * 1.6));
    return vec4<f32>(adapted + STORED_OFFSET, 0.0, 0.0, 1.0);
}
