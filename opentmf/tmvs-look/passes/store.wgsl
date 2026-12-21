// Copies a 1x1 value into a persistent target (the only thing a pack keeps between frames, spec 8.3).
// A pass cannot read and write the same target, so the focus and the exposure are computed into a plain target
// (adapt_next, focus_next) and stored here. inputs: the plain r32float target -> the persistent one.
@group(1) @binding(0) var value_tex: texture_2d<f32>;

@fragment
fn fs_main(in: VsOut) -> @location(0) vec4<f32> {
    return vec4<f32>(textureLoad(value_tex, vec2<i32>(0, 0), 0).r, 0.0, 0.0, 1.0);
}
