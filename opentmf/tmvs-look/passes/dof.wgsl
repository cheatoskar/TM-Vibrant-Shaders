// TMVS depth of field (shaders/tmvs.hlsl PS_Focus, circleOfConfusion, PS_DofBlur, dofComposite), slot hdr.
// The host prepends the prelude (docs/PLUGIN-API.md 8.3 of OpenTMF): Frame, Params, samp, linear_depth, view_ray, VsOut.
//
// fs_blur   inputs: scene, scene, depth, focus            -> dof_a (half resolution)
// fs_smooth inputs: dof_a, dof_a, depth, focus            -> dof_b (half resolution)
// fs_main   inputs: scene, dof_b, depth, focus, dof_full  -> cine  (full resolution)
// Photo mode (frame.mode.w 1; the host skips both passes elsewhere), full resolution, src/pipeline.cpp:4111-4141:
// fs_photo_blur   inputs: scene, scene, depth, focus, scene -> cine
// fs_photo_smooth inputs: cine, scene, depth, focus, scene  -> dof_full (skipped: `scene`, which fs_main does not read)
// Only fs_main reads the fifth input; the other passes list one because the module declares it.
//
// `focus` is the host's (PLUGIN-API 8.3): TMVS' PS_Focus with DofAutofocus and FocusDistance, eased over time.
//
// Differences to TMVS (README, "What is not in it"): the video export blurs at half resolution (TMVS: full, as
// in photo mode), and there is no camera motion blur (it reprojects with the world matrices the prelude does not have).
@group(1) @binding(0) var src_tex: texture_2d<f32>;
@group(1) @binding(1) var aux_tex: texture_2d<f32>;
@group(1) @binding(2) var depth_tex: texture_2d<f32>;
@group(1) @binding(3) var focus_tex: texture_2d<f32>;
@group(1) @binding(4) var full_tex: texture_2d<f32>;

const SKY_Z: f32 = 60000.0;

// View z in metres (TMVS: SKY_Z on the sky). The depth is an r32float copy, which the host binds unfiltered:
// textureLoad, no sampling.
fn view_z(uv: vec2<f32>) -> f32 {
    let dims = vec2<i32>(textureDimensions(depth_tex));
    let px = clamp(vec2<i32>(uv * vec2<f32>(dims)), vec2<i32>(0), dims - 1);
    let d = textureLoad(depth_tex, px, 0).r;
    if (d <= 0.0) {
        return SKY_Z;
    }
    return min(linear_depth(d), SKY_Z);
}

// TMVS reads the blur's depth from a half-resolution copy of the normal/depth buffer, point sampled, the closest
// of each 2x2 block (PS_DownsampleND, shaders/tmvs.hlsl:270): the same here, from the full-resolution copy.
fn view_z_half(uv: vec2<f32>) -> f32 {
    let dims = vec2<f32>(textureDimensions(depth_tex));
    let half_dims = ceil(dims * 0.5);
    let cell = clamp(floor(uv * half_dims), vec2<f32>(0.0), half_dims - 1.0);
    let c = (cell + 0.5) / half_dims;
    let o = 0.5 / dims;
    return min(min(view_z(c + vec2<f32>(-o.x, -o.y)), view_z(c + vec2<f32>(o.x, -o.y))),
               min(view_z(c + vec2<f32>(-o.x, o.y)), view_z(c + vec2<f32>(o.x, o.y))));
}

// The depth a blur pass reads: TMVS binds the full or the half copy with the target's size (pipeline.cpp:4132).
fn blur_z(uv: vec2<f32>, full: bool) -> f32 {
    if (full) {
        return view_z(uv);
    }
    return view_z_half(uv);
}

// Interleaved gradient noise (TMVS ign; the frame number turns it as TMVS' TAA index does).
fn ign(pixel: vec2<f32>) -> f32 {
    let p = pixel + frame.time.w * 5.588238;
    return fract(52.9829189 * fract(dot(p, vec2<f32>(0.06711056, 0.00583715))));
}

// frame.mode.x: 0 race, 1 replay, 2 replay editor, 3 video export, 4 menu. TMVS (src/plugin.cpp:6253, cinematic =
// engine::cinematicActive() || exporting): with CinematicOnlyInReplays the depth of field runs in replays, the
// replay editor and the video export, and not in a race or a menu.
fn cinematic_mode() -> bool {
    return frame.mode.x > 0.5 && frame.mode.x < 3.5;
}

fn dof_on() -> bool {
    return params.DepthOfField > 0.0 && (params.CinematicOnlyInReplays == 0 || cinematic_mode());
}

// Photo mode: TMVS' best settings too, and the full resolution.
fn photo() -> bool {
    return frame.mode.w > 0.5;
}

// The video export takes TMVS' best settings (src/pipeline.cpp:4114 "best": 64 and 32 samples, no per-pixel turn).
fn best() -> bool {
    return frame.mode.x > 2.5 && frame.mode.x < 3.5;
}

// Only where the host has no focus (0: its TMVS chain does not run), and not eased: FocusDistance, else the harmonic
// mean of nine depths around (0.5, 0.56).
fn focus_target() -> f32 {
    if (params.FocusDistance > 0.0) {
        return params.FocusDistance;
    }
    var inv = 0.0;
    for (var j = -1; j <= 1; j++) {
        for (var i = -1; i <= 1; i++) {
            let z = view_z(vec2<f32>(0.5, 0.56) + vec2<f32>(f32(i), f32(j)) * 0.05);
            inv += 1.0 / min(z, 3000.0);
        }
    }
    return 9.0 / inv;
}

fn focus_distance() -> f32 {
    let host = textureLoad(focus_tex, vec2<i32>(0, 0), 0).r;
    if (host > 0.0) {
        return host;
    }
    return focus_target();
}

fn max_px() -> f32 {
    return params.BokehSize * frame.size.y / 1080.0;
}

// Signed blur radius in full-resolution pixels (negative = in front of the focus plane).
fn coc(z: f32, focus: f32) -> f32 {
    return clamp((1.0 - focus / max(z, 0.1)) * params.DepthOfField * 2.5, -1.0, 1.0) * max_px();
}

// Gathered bokeh on a golden-angle spiral (PS_DofBlur). n samples, rotation share, reach.
fn gather(uv: vec2<f32>, pixel: vec2<f32>, n: i32, turn: f32, radius: f32, full: bool) -> vec4<f32> {
    let focus = focus_distance();
    let z = blur_z(uv, full);
    let c0 = abs(coc(z, focus));
    let mp = max_px();
    let reach_px = mp * radius;
    var sum = textureSampleLevel(src_tex, samp, uv, 0.0).rgb;
    var wsum = 1.0;
    var foreground = 0.0;
    let rot = ign(pixel) * 6.2832 * turn;
    var dir = vec2<f32>(cos(rot), sin(rot));
    // HLSL mul(float2x2(a, b, c, d), v) = (a v.x + b v.y, c v.x + d v.y).
    for (var i = 0; i < n; i++) {
        let r = sqrt((f32(i) + 0.5) / f32(n)) * reach_px;
        dir = vec2<f32>(-0.737369 * dir.x - 0.675490 * dir.y, 0.675490 * dir.x - 0.737369 * dir.y);
        let suv = uv + dir * r * frame.size.zw;
        let sz = blur_z(suv, full);
        let scoc = abs(coc(sz, focus));
        let in_front = sz < z;
        let reach = select(min(scoc, c0), scoc, in_front);
        let w = saturate(reach - r + 1.0);
        if (in_front) {
            foreground = max(foreground, w * saturate(scoc / mp * 4.0));
        }
        sum += textureSampleLevel(src_tex, samp, suv, 0.0).rgb * w;
        wsum += w;
    }
    return vec4<f32>(sum / wsum, max(saturate(c0 / mp * 4.0), foreground));
}

@fragment
fn fs_blur(in: VsOut) -> @location(0) vec4<f32> {
    if (!dof_on() || photo()) {
        return vec4<f32>(0.0);
    }
    let b = best();
    return gather(in.uv, in.pos.xy, select(16, 64, b), select(1.0, 0.0, b), 1.0, false);
}

// The second, smaller pass smooths the grain of the 16 samples and the rings on bright lights.
@fragment
fn fs_smooth(in: VsOut) -> @location(0) vec4<f32> {
    if (!dof_on() || photo()) {
        return vec4<f32>(0.0);
    }
    let b = best();
    return gather(in.uv, in.pos.xy, select(12, 32, b), select(1.0, 0.0, b), 0.3, false);
}

@fragment
fn fs_photo_blur(in: VsOut) -> @location(0) vec4<f32> {
    if (!dof_on()) {
        return vec4<f32>(0.0);
    }
    return gather(in.uv, in.pos.xy, 64, 0.0, 1.0, true);
}

@fragment
fn fs_photo_smooth(in: VsOut) -> @location(0) vec4<f32> {
    if (!dof_on()) {
        return vec4<f32>(0.0);
    }
    return gather(in.uv, in.pos.xy, 32, 0.0, 0.3, true);
}

// dofComposite: src = the sharp scene, aux = the blur (a = how much blur covers the pixel).
@fragment
fn fs_main(in: VsOut) -> @location(0) vec4<f32> {
    let sharp = textureSampleLevel(src_tex, samp, in.uv, 0.0).rgb;
    if (!dof_on()) {
        return vec4<f32>(sharp, 1.0);
    }
    var blur = textureSampleLevel(aux_tex, samp, in.uv, 0.0);
    if (photo()) {
        blur = textureSampleLevel(full_tex, samp, in.uv, 0.0);
    }
    return vec4<f32>(mix(sharp, blur.rgb, smoothstep(0.05, 0.35, blur.a)), 1.0);
}
