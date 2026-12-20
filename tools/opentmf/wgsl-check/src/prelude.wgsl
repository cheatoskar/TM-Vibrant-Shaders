// The host prelude of OpenTMF shader packs as docs/PLUGIN-API.md 8.3 (draft rev. 2, 20.12.2026) describes it; our
// copy, until the host exists. The PARAMS marker below becomes struct Params, generated from plugin.json.
struct Frame {
  size: vec4<f32>,         // w, h, 1/w, 1/h (of the view)
  time: vec4<f32>,         // seconds (video: the video clock), delta, frame number, jitter index
  depth_lin: vec4<f32>,    // near, far, factors for linear_depth() (reversed Z, infinite far possible)
  view: vec4<f32>,         // tan(fov_x/2), tan(fov_y/2), aspect, 0
  sun: vec4<f32>,          // sun on screen (uv) xy, z: visible 0..1, w: above the horizon 0..1
  sun_color: vec4<f32>,    // linear, w: moon instead of sun
  sun_view: vec4<f32>,     // sun direction in camera space, w = 0
  fog: vec4<f32>,          // colour linear, w: the original's density
  mood: vec4<f32>,         // x: 0 Sunrise 1 Day 2 Sunset 3 Night, y: night 0..1, z: sunset 0..1, w: improved look on
  exposure: vec4<f32>,     // x: the host's exposure, y: knee of the tone curve, z: slot (0 after-scene, 1 hdr)
}
@group(0) @binding(0) var<uniform> frame: Frame;
//PARAMS//
@group(0) @binding(1) var<uniform> params: Params;
@group(0) @binding(2) var samp: sampler;

// Metres in front of the camera (view z). Reversed Z: d = 0 is infinitely far (the sky).
fn linear_depth(d: f32) -> f32 {
  return frame.depth_lin.z / max(d + frame.depth_lin.w, 1e-9);
}

// Camera space, z = 1 (distance = linear_depth x length); no world coordinates.
fn view_ray(uv: vec2<f32>) -> vec3<f32> {
  return vec3<f32>((uv.x * 2.0 - 1.0) * frame.view.x, (1.0 - uv.y * 2.0) * frame.view.y, 1.0);
}

struct VsOut { @builtin(position) pos: vec4<f32>, @location(0) uv: vec2<f32> }
