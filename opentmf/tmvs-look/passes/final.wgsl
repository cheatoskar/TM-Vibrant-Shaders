// TMVS final grade (shaders/tmvs.hlsl PS_Final up to the vignette: chromatic aberration, bloom, lens flare,
// exposure, grade, tone curve, vignette), slot hdr. Writes "scene": display-referred linear light 0..1.
// The host's own tone curve and colour grade after the hdr slot must then do nothing (tmvs-needs.md).
//
// inputs: cine (the scene after the depth of field, linear light), bu1 (bloom, 1/2), bd3 (pyramid level 1/8,
//         lens flare), depth, adapted (auto exposure, the log luminance + 200 meter.wgsl stored), lamps (the host's
//         lamp pyramid, TMVS s10: 1/8 size, rgb the lamps' glare light, a what the haze took from them)
//
// Not here, because they are not screen passes: the light shafts (GodRays, the host's improved.shafts adds them
// before this slot), the night-map lamp floor (only without EngineLights; it is the only use of the materials mask s13
// in PS_Final, with the game's own image s8, which a pack does not get) and the older games' white keeping (ESWC,
// Sunrise, Original only).
@group(1) @binding(0) var scene_tex: texture_2d<f32>;
@group(1) @binding(1) var bloom_tex: texture_2d<f32>;
@group(1) @binding(2) var flare_tex: texture_2d<f32>;
@group(1) @binding(3) var depth_tex: texture_2d<f32>;
@group(1) @binding(4) var adapted_tex: texture_2d<f32>;
@group(1) @binding(5) var lamps_tex: texture_2d<f32>;

const STORED_OFFSET: f32 = 200.0;

const SKY_Z: f32 = 60000.0;

fn luma(c: vec3<f32>) -> f32 {
    return dot(c, vec3<f32>(0.2126, 0.7152, 0.0722));
}

fn view_z(uv: vec2<f32>) -> f32 {
    let dims = vec2<i32>(textureDimensions(depth_tex));
    let px = clamp(vec2<i32>(uv * vec2<f32>(dims)), vec2<i32>(0), dims - 1);
    let d = textureLoad(depth_tex, px, 0).r;
    if (d <= 0.0) {
        return SKY_Z;
    }
    return min(linear_depth(d), SKY_Z);
}

// TMVS u_SunScreen.z: the sun's on-screen fade (0.3 of the screen beyond its edges), in front of the camera,
// by day only (a moon throws no ghosts).
fn sun_fade() -> f32 {
    let s = frame.sun.xy;
    let edge = min(min(s.x + 0.3, 1.3 - s.x), min(s.y + 0.3, 1.3 - s.y));
    return smoothstep(0.0, 0.3, edge) * smoothstep(0.05, 0.3, frame.sun_view.z) * frame.sun.w * (1.0 - frame.sun_color.w);
}

// TMVS c9: the preset's sun colour, blended towards the game's light colour (its brightness the preset's).
fn sun_colour() -> vec3<f32> {
    let preset = params.SunColor.rgb;
    // The black hole's light: the warm white of its inner disk (src/pipeline.cpp:672-676, blackHoleLights in pipeline.h:217).
    if ((params.SkyMode == 3 || params.SkyMode == 5) && params.SkyEffectSize > 0.0) {
        return vec3<f32>(1.0, 0.8, 0.6) * (luma(preset) / 0.83);
    }
    // TMVS blends the light's colour as the game sets it (src/plugin.cpp:7739, src/pipeline.cpp:664-671); the host's is
    // linearised.
    let lin = max(frame.sun_color.rgb, vec3<f32>(0.0));
    let game = select(1.055 * pow(lin, vec3<f32>(1.0 / 2.4)) - 0.055, lin * 12.92, lin <= vec3<f32>(0.0031308));
    let game_luma = luma(game);
    if (game_luma <= 1e-3) {
        return preset;
    }
    return mix(preset, game * (luma(preset) / game_luma), params.GameSunColor);
}

fn shoulder_curve(x: vec3<f32>, top: f32) -> vec3<f32> {
    // Linear below the knee, then a long exponential shoulder that only reaches white for real light.
    let knee = select(0.5, clamp(params.ToneKnee, 0.2, 0.95), params.ToneKnee > 0.0);
    let over = max(x - knee, vec3<f32>(0.0));
    // GameHdr: light above the game's white is real, not guessed; a longer shoulder spreads it (shaders/tmvs.hlsl:4706-4708).
    // TMVS: u_Clean.y = 1 when the lighting pass has the game's float image (src/pipeline.cpp:3292, in.hdr from
    // src/plugin.cpp:5941-5942). OpenTMF draws that float image exactly when the TMVS chain runs with tmvs.GameHdr > 0.5
    // (its renderer.rs:2431); this pack binds tmvs.GameHdr, so the chain runs whenever the pack does.
    let width = select(1.7, 3.0, params.GameHdr != 0);
    let shoulder = knee + (top - knee) * (1.0 - exp(-over / ((top - knee) * width)));
    return select(shoulder, x, x < vec3<f32>(knee));
}

fn tonemap(x: vec3<f32>) -> vec3<f32> {
    // Half per channel (bright lights go towards white), half on the brightest channel (keeps the hue).
    let peak = max(x.r, max(x.g, x.b));
    let hue = x * (shoulder_curve(vec3<f32>(peak), 1.0).x / max(peak, 1e-5));
    return mix(shoulder_curve(x, 1.0), hue, 0.5);
}

fn grade(c_in: vec3<f32>) -> vec3<f32> {
    var c = c_in;
    // White balance.
    c *= vec3<f32>(1.0 + params.Temperature * 0.18, 1.0 - params.Tint * 0.1, 1.0 - params.Temperature * 0.18);
    // Contrast around mid grey in log space.
    let lc = (log2(max(c, vec3<f32>(1e-5))) - log2(0.18)) * params.Contrast + log2(0.18);
    c = exp2(lc);
    // Lift / gamma / gain.
    c = c * params.Gain + params.Lift * (1.0 - c);
    c = pow(max(c, vec3<f32>(0.0)), vec3<f32>(1.0 / params.Gamma));
    // Vibrance (dull colours more) and saturation.
    let l = luma(c);
    let mx = max(c.r, max(c.g, c.b));
    let mn = min(c.r, min(c.g, c.b));
    let sat = (mx - mn) / max(mx, 1e-4);
    c = mix(vec3<f32>(l), c, 1.0 + params.Vibrance * (1.0 - sat));
    c = mix(vec3<f32>(l), c, params.Saturation);
    // Split toning: cool shadows (sky colour), warm highlights (sun colour).
    let sky = params.SkyColor.rgb;
    let sun = sun_colour();
    let cool = sky / max(luma(sky), 1e-3);
    let warm = sun / max(luma(sun), 1e-3);
    let w = smoothstep(0.0, 0.6, l);
    c *= mix(vec3<f32>(1.0), mix(cool, warm, w), params.SplitToning * 0.25);
    return max(c, vec3<f32>(0.0));
}

fn flare_source(uv: vec2<f32>) -> vec3<f32> {
    // Only the brightest far parts (sun, lamps) throw ghosts.
    let c = textureSampleLevel(flare_tex, samp, uv, 0.0).rgb;
    return max(c - 2.5, vec3<f32>(0.0)) * smoothstep(25.0, 60.0, view_z(uv));
}

fn lens_flare(uv: vec2<f32>) -> vec3<f32> {
    var sum = vec3<f32>(0.0);
    let to_center = 0.5 - uv;
    let tints = array<vec3<f32>, 4>(vec3<f32>(1.0, 0.7, 0.4), vec3<f32>(0.45, 0.75, 1.0), vec3<f32>(0.75, 1.0, 0.55), vec3<f32>(1.0, 0.55, 0.85));
    for (var i = 1; i <= 4; i++) {
        let g = uv + to_center * (f32(i) * 0.5);
        let fade = pow(saturate(1.0 - length(g - 0.5) / 0.7), 2.0);
        sum += flare_source(g) * fade * tints[i - 1] * (1.0 / f32(i));
    }
    return sum;
}

@fragment
fn fs_main(in: VsOut) -> @location(0) vec4<f32> {
    let uv = in.uv;
    // Chromatic aberration towards the screen edges.
    let d = uv - 0.5;
    let ca = d * dot(d, d) * params.ChromaticAberration * 0.03;
    var c = textureSampleLevel(scene_tex, samp, uv, 0.0).rgb;
    if (params.ChromaticAberration > 0.0) {
        c.r = textureSampleLevel(scene_tex, samp, uv - ca, 0.0).r;
        c.b = textureSampleLevel(scene_tex, samp, uv + ca, 0.0).b;
    }
    // Bloom.
    let bloom = textureSampleLevel(bloom_tex, samp, uv, 0.0).rgb;
    c = mix(c, bloom, params.Bloom);
    // Lamp glare (shaders/tmvs.hlsl:4794, scale as src/pipeline.cpp:4263-4264): some of the light the lighting pass took
    // from the lamps' core (LampGlare, the pyramid's weights 1.2^i, i = 0..4: 7.4416), and the light the haze took from
    // them, scattered around them in the air (LampHaze, 5 levels of weight 1), in their colour. The host's pyramid holds
    // the lamps' light at Floodlights 1 and is black without the chain, without GameHdr or with both knobs at 0.
    let lamp_glare = params.Floodlights * clamp(params.LampGlare, 0.0, 1.0) * 0.4 / 7.4416;
    let lamp_haze = params.Floodlights * max(params.LampHaze, 0.0) / 5.0;
    if (lamp_glare + lamp_haze > 0.0) {
        let lamp = textureSampleLevel(lamps_tex, samp, uv, 0.0);
        let tint = min((lamp.rgb + vec3<f32>(1e-5)) / (luma(lamp.rgb) + 1e-5), vec3<f32>(3.0));
        c += lamp.rgb * lamp_glare + tint * lamp.a * lamp_haze;
    }
    // Lens flare: ghosts of the visible sun only.
    let fade = sun_fade();
    if (params.LensFlare * fade > 0.0) {
        c += lens_flare(uv) * params.LensFlare * 0.35 * fade;
    }
    // Exposure: manual EV and part auto exposure towards middle grey (night stays dark).
    let avg_log = textureLoad(adapted_tex, vec2<i32>(0, 0), 0).r - STORED_OFFSET;
    // TMVS: nightSky || mapNight (src/pipeline.cpp:698); nightSky = SkyMode >= 2 without the ring world, 5 (:627-628).
    let night_sky = params.SkyMode >= 2 && params.SkyMode != 5;
    let auto_amount = params.AutoExposure * select(1.0, 0.3, night_sky || frame.mood.x > 2.5);
    let auto_ev = clamp(log2(0.2) - avg_log, -1.5, 0.15) * auto_amount;
    c *= exp2(params.Exposure) * exp2(auto_ev);
    c = grade(c);
    c = tonemap(c);
    // Vignette.
    c *= saturate(1.0 - dot(d, d) * params.Vignette * 1.6);
    return vec4<f32>(min(c, vec3<f32>(1.0)), 1.0);
}
