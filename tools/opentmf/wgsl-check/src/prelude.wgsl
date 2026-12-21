// The host prelude of OpenTMF shader packs: crates/tmf-shaderpack/src/prelude.rs of OpenTMF commit f891dc9 (docs/PLUGIN-API.md
// 8.3), copied; the PARAMS marker below becomes struct Params, generated from plugin.json as the host does.
struct Frame {
    size: vec4<f32>,       // w, h, 1/w, 1/h
    time: vec4<f32>,       // seconds (video clock in the export), delta, frame number, jitter index
    depth_lin: vec4<f32>,  // near, far (0 = infinite), a, b: linear_depth(d) = a / (d + b), reversed Z
    view: vec4<f32>,       // tan(fov_x / 2), tan(fov_y / 2), aspect, 0
    sun: vec4<f32>,        // sun on the image (uv, y down), z: on-screen weight 0..1, w: above the horizon 0..1
    sun_color: vec4<f32>,  // linear, w: 1 = moon
    sun_view: vec4<f32>,   // towards the sun in camera space (x right, y up, z forward), w = 0
    fog: vec4<f32>,        // fog colour linear, w: the original's fog density (1 / fog end distance)
    mood: vec4<f32>,       // x: 0 Sunrise 1 Day 2 Sunset 3 Night, y: night 0..1, z: sunset 0..1, w: improved look on
    exposure: vec4<f32>,   // x: host exposure, y: host tone-curve knee, z: slot (0 after-scene, 1 hdr), w: 1 = a pack owns the tone curve
    mode: vec4<f32>,       // x: 0 race, 1 replay, 2 replay editor, 3 video export, 4 menu
}
@group(0) @binding(0) var<uniform> frame: Frame;
//PARAMS//
@group(0) @binding(1) var<uniform> params: Params;
@group(0) @binding(2) var samp: sampler;

// Metres along the view axis in front of the camera.
fn linear_depth(d: f32) -> f32 {
    return frame.depth_lin.z / max(d + frame.depth_lin.w, 1e-9);
}

// Camera space, z = 1 (distance = linear_depth(d) * length(view_ray(uv))); no world coordinates.
fn view_ray(uv: vec2<f32>) -> vec3<f32> {
    return vec3<f32>((uv.x * 2.0 - 1.0) * frame.view.x, (1.0 - uv.y * 2.0) * frame.view.y, 1.0);
}

struct VsOut {
    @builtin(position) pos: vec4<f32>,
    @location(0) uv: vec2<f32>,
}
