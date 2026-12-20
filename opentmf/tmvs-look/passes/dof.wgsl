// TMVS depth of field (shaders/tmvs.hlsl PS_Focus, circleOfConfusion, PS_DofBlur, dofComposite), slot hdr.
// The host prepends the prelude (docs/PLUGIN-API.md 8.3 of OpenTMF): Frame, Params, samp, linear_depth, view_ray, VsOut.
//
// fs_blur   inputs: scene (linear light), depth           -> dof_a (half resolution)
// fs_smooth inputs: dof_a, depth                          -> dof_b (half resolution)
// fs_main   inputs: scene, dof_b, depth                   -> cine  (full resolution)
//
// Differences to TMVS: the auto focus is measured every frame (TMVS eases it over a quarter of a second
// in a 1x1 target kept between frames; packs keep nothing), and there is no focus on the car (that needs
// the car's position) and no click focus (photo mode). CinematicOnlyInReplays (TMVS default on) keeps the blur
// out of races; the prelude does not say yet whether a replay or the video export runs, so with it on the blur
// stays off everywhere until the host tells (tmvs-needs.md).
@group(1) @binding(0) var src_tex: texture_2d<f32>;
@group(1) @binding(1) var aux_tex: texture_2d<f32>;
@group(1) @binding(2) var depth_tex: texture_2d<f32>;

const SKY_Z: f32 = 60000.0;

// View z in metres (TMVS: SKY_Z on the sky).
fn view_z(uv: vec2<f32>) -> f32 {
    let dims = vec2<i32>(textureDimensions(depth_tex));
    let px = clamp(vec2<i32>(uv * vec2<f32>(dims)), vec2<i32>(0), dims - 1);
    let d = textureLoad(depth_tex, px, 0).r;
    if (d <= 0.0) {
        return SKY_Z;
    }
    return min(linear_depth(d), SKY_Z);
}

// Interleaved gradient noise (TMVS ign; the frame number turns it as TMVS' TAA index does).
fn ign(pixel: vec2<f32>) -> f32 {
    let p = pixel + frame.time.w * 5.588238;
    return fract(52.9829189 * fract(dot(p, vec2<f32>(0.06711056, 0.00583715))));
}

// PS_Focus without the easing: FocusDistance, else the harmonic mean of nine depths around (0.5, 0.56).
fn focus_distance() -> f32 {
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

fn dof_on() -> bool {
    return params.DepthOfField > 0.0 && params.CinematicOnlyInReplays == 0;
}

fn max_px() -> f32 {
    return params.BokehSize * frame.size.y / 1080.0;
}

// Signed blur radius in full-resolution pixels (negative = in front of the focus plane).
fn coc(z: f32, focus: f32) -> f32 {
    return clamp((1.0 - focus / max(z, 0.1)) * params.DepthOfField * 2.5, -1.0, 1.0) * max_px();
}

// Gathered bokeh on a golden-angle spiral (PS_DofBlur). n samples, rotation share, reach.
fn gather(uv: vec2<f32>, pixel: vec2<f32>, n: i32, turn: f32, radius: f32) -> vec4<f32> {
    let focus = focus_distance();
    let z = view_z(uv);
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
        let sz = view_z(suv);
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
    if (!dof_on()) {
        return vec4<f32>(0.0);
    }
    return gather(in.uv, in.pos.xy, 16, 1.0, 1.0);
}

// The second, smaller pass smooths the grain of the 16 samples and the rings on bright lights.
@fragment
fn fs_smooth(in: VsOut) -> @location(0) vec4<f32> {
    if (!dof_on()) {
        return vec4<f32>(0.0);
    }
    return gather(in.uv, in.pos.xy, 12, 1.0, 0.3);
}

// dofComposite: src = the sharp scene, aux = the blur (a = how much blur covers the pixel).
@fragment
fn fs_main(in: VsOut) -> @location(0) vec4<f32> {
    let sharp = textureSampleLevel(src_tex, samp, in.uv, 0.0).rgb;
    if (!dof_on()) {
        return vec4<f32>(sharp, 1.0);
    }
    let blur = textureSampleLevel(aux_tex, samp, in.uv, 0.0);
    return vec4<f32>(mix(sharp, blur.rgb, smoothstep(0.05, 0.35, blur.a)), 1.0);
}
