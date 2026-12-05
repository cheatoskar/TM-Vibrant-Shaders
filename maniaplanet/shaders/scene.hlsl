// TM Vibrant Shaders for ManiaPlanet: the scene effects on the engine's HDR image (shader model 5).
// Ported from the TMNF mod (shaders/tmvs.hlsl), but on what ManiaPlanet's deferred renderer knows:
// its normals, its albedo, its light mask (sun shadow map, ambient) and its sun. Where TMNF had to
// guess light out of a finished 8-bit picture, the engine's own lighting is taken apart here: the
// sun part, the ambient part and what is left (light maps, lamps, neon, specular).
//
// Per frame (effects.cpp):
//   PS_DownsampleND (half, 2 targets) -> PS_OcclusionShadow (half) -> PS_BilateralBlur x2
//   -> PS_GI (quarter) -> PS_GITemporal -> PS_SpillDown (quarter; Quality 2: PS_SpillSource (full)
//   -> PS_SpillDownSource) -> PS_SpillBlur x2 -> PS_SpillTemporal
//   -> [sky, clouds: sky.hlsl] -> PS_Lighting (full, the result) -> [weather, cinema]
// entries: PS_DownsampleND:ps_5_0 PS_OcclusionShadow:ps_5_0 PS_BilateralBlur:ps_5_0 PS_GI:ps_5_0 PS_GITemporal:ps_5_0 PS_SpillDown:ps_5_0 PS_SpillSource:ps_5_0 PS_SpillDownSource:ps_5_0 PS_SpillBlur:ps_5_0 PS_SpillTemporal:ps_5_0 PS_Lighting:ps_5_0 PS_LightingMoon:ps_5_0
#include "common.hlsli"
#include "sky.hlsli"
#include "weather.hlsli"

// ---------------------------------------------------------------------------------
// Half-resolution normal/depth and colour.
//   out0 = view normal (xyz), view z (w, SKY_Z for the sky): the closest of each 2x2 block
//   out1 = the engine's image (exposed, bright lights limited): what GI and neon light read
// ---------------------------------------------------------------------------------
float3 normalFromDepth(float2 uv, float zc)
{
    float2 px = u_Screen.zw;
    float zl = engineZ(uv - float2(px.x, 0)), zr = engineZ(uv + float2(px.x, 0));
    float zu = engineZ(uv - float2(0, px.y)), zd = engineZ(uv + float2(0, px.y));
    float zl2 = engineZ(uv - float2(2 * px.x, 0)), zr2 = engineZ(uv + float2(2 * px.x, 0));
    float zu2 = engineZ(uv - float2(0, 2 * px.y)), zd2 = engineZ(uv + float2(0, 2 * px.y));
    float3 pc = viewPosition(uv, zc);
    bool useLeft = abs(2 * zl - zl2 - zc) < abs(2 * zr - zr2 - zc);
    bool useUp = abs(2 * zu - zu2 - zc) < abs(2 * zd - zd2 - zc);
    float3 dx = useLeft ? pc - viewPosition(uv - float2(px.x, 0), zl) : viewPosition(uv + float2(px.x, 0), zr) - pc;
    float3 dy = useUp ? pc - viewPosition(uv - float2(0, px.y), zu) : viewPosition(uv + float2(0, px.y), zd) - pc;
    float3 n = normalize(cross(dx, dy));
    if (dot(n, pc) > 0) n = -n;
    return n;
}

// The surface normal (view space) to light with: the engine's, facing the camera.
float3 surfaceNormal(float2 uv, float z)
{
    float3 n;
    if (u_Engine.x < 0.5)
        n = normalFromDepth(uv, z);
    else
    {
        n = engineNormal(uv);
        if (dot(n, viewPosition(uv, z)) > 0.0) n = -n;
    }
    return n;
}

struct NDOut
{
    float4 nd : SV_Target0;
    float4 colour : SV_Target1;
};

NDOut PS_DownsampleND(VSOut i)
{
    float2 o = u_Screen.zw * 0.5;
    float4 best = float4(0, 0, 1, SKY_Z);
    float2 bestUV = i.uv;
    float3 colour = 0;
    [unroll] for (int k = 0; k < 4; k++)
    {
        float2 suv = i.uv + float2(k & 1 ? o.x : -o.x, k & 2 ? o.y : -o.y);
        float z = engineZ(suv);
        if (z < best.w)
        {
            best.w = z;
            bestUV = suv;
        }
        // Limited: the sun's glare must not light up whole walls by bounce.
        colour += min(engineColour(suv), 6.0);
    }
    NDOut r;
    r.nd = best.w < SKY_Z ? float4(surfaceNormal(bestUV, best.w), best.w) : float4(0, 0, 1, SKY_Z);
    r.colour = float4(colour * 0.25, 1);
    return r;
}

// ---------------------------------------------------------------------------------
// Ambient occlusion and contact shadows (half res). The engine has a sun shadow map: these add
// what it is too coarse for, the occlusion in corners and the short shadows of small things.
//   t0 = half normal/depth. out.r = AO visibility, out.g = sun visibility
// ---------------------------------------------------------------------------------
float4 PS_OcclusionShadow(VSOut i) : SV_Target
{
    float2 uv = i.uv;
    float4 nd = t0_tex(uv);
    if (nd.w >= SKY_Z) return float4(1, 1, 1, 1);
    float3 p = viewPosition(uv, nd.w);
    float3 n = nd.xyz;
    float noise = ign(i.pos.xy);
    float noise2 = u_Temporal.x > 0.5 ? frac(hash12(i.pos.xy + 17.31) + u_Temporal.z * 0.618034) : ign(i.pos.xy + float2(47.0, 17.0));

    // --- Ambient occlusion (horizon-based, normal-aware) ---
    float radius = u_Light.y;
    float projScale = abs(u_Proj.y) * 0.5 * u_Screen.y * 0.5; // half-res pixels per metre at z = 1
    float radiusPx = clamp(radius * projScale / p.z, 3.0, u_Screen.y * 0.1);
    float occlusion = 0.0;
    float samples = u_Quality.x;
    float angle = noise * 2.0 * PI;
    [loop] for (int k = 0; k < (int)samples; k++)
    {
        float t = (k + noise2) / samples;
        float a = angle + t * 9.0 * 2.0 * PI;
        float2 suv = uv + float2(cos(a), sin(a)) * (radiusPx * t + 1.0) * u_Screen.zw * 2.0;
        float3 v = viewPosition(suv, t0_tex(suv).w) - p;
        float vv = dot(v, v);
        float cosine = dot(v, n) * rsqrt(vv + 1e-6);
        float minDist = 0.004 * p.z;
        occlusion += saturate(cosine - 0.12) * saturate(1.0 - vv / (radius * radius)) * saturate(vv / (minDist * minDist) - 1.0);
    }
    float ao = saturate(1.0 - occlusion * 2.2 / samples);
    ao = ao * ao;
    ao = lerp(1.0, ao, saturate(1.5 - p.z / (250.0 * u_Water.w)));

    // --- Contact shadows: short screen-space rays towards the engine's sun ---
    float sunVis = 1.0;
    float3 l = worldToViewDir(u_SunOut.yzw);
    float ndl = dot(n, l);
    if (u_Engine2.x > 0.5 && ndl > 0.0 && u_Light.z > 0.0)
    {
        float steps = u_Quality.y;
        float maxLen = u_Light.w;
        float3 origin = p + n * (0.02 + p.z * 0.002);
        float hit = 0.0;
        [loop] for (int s = 0; s < (int)steps; s++)
        {
            float t = (s + noise) / steps;
            t = t * t * maxLen + 0.05;
            float3 q = origin + l * t;
            if (q.z <= 0.06) break;
            float2 quv = projectToUV(q);
            if (any(quv < 0.0) || any(quv > 1.0)) break;
            float sceneZ = engineZ(quv);
            float delta = q.z - sceneZ;
            if (delta > 0.015 + q.z * 0.002 && delta < 0.3 + t * 0.12)
            {
                float edge = min(min(quv.x, 1.0 - quv.x), min(quv.y, 1.0 - quv.y));
                hit = saturate(edge * 20.0);
                break;
            }
        }
        hit *= saturate(ndl * 6.0);
        sunVis = 1.0 - hit * saturate(1.5 - p.z / (300.0 * u_Water.w));
    }
    return float4(ao, sunVis, 1, 1);
}

// Depth-aware separable blur (half res). t0 = AO/shadow, t1 = half normal/depth,
// u_Pass0.xy = direction * texel.
float4 PS_BilateralBlur(VSOut i) : SV_Target
{
    float4 centreND = t1_tex(i.uv);
    float3 sum = 0;
    float wsum = 0;
    [unroll] for (int k = -4; k <= 4; k++)
    {
        float2 suv = i.uv + u_Pass0.xy * k;
        float4 nd = t1_tex(suv);
        float w = exp(-k * k / 10.0);
        w *= exp(-abs(nd.w - centreND.w) / (0.02 * centreND.w + 0.05));
        w *= pow(saturate(dot(nd.xyz, centreND.xyz)), 4.0) + 0.001;
        sum += t0_tex(suv).rgb * w;
        wsum += w;
    }
    return float4(sum / max(wsum, 1e-4), 1);
}

// ---------------------------------------------------------------------------------
// Bounce light (quarter res): every visible surface facing this one lights it with its colour.
//   t0 = half normal/depth, t1 = half colour. u_Pass0.x = samples, u_Pass0.y = radius (m),
//   u_Pass0.z = frame. out.rgb = bounced light (display linear)
// ---------------------------------------------------------------------------------
float4 PS_GI(VSOut i) : SV_Target
{
    float2 uv = i.uv;
    float4 nd = t0_tex(uv);
    if (nd.w >= SKY_Z) return 0;
    float3 p = viewPosition(uv, nd.w);
    float3 n = nd.xyz;
    float2 seed = i.pos.xy + u_Pass0.z * 5.588238;
    float noise = frac(52.9829189 * frac(dot(seed, float2(0.06711056, 0.00583715))));
    float noise2 = frac(hash12(i.pos.xy + 41.7) + u_Pass0.z * 0.618034);
    float radius = u_Pass0.y;
    float projScale = abs(u_Proj.y) * 0.5 * u_Screen.y * 0.25;
    float radiusPx = clamp(radius * projScale / p.z, 2.0, u_Screen.y * 0.08);
    float samples = u_Pass0.x;
    float3 sum = 0;
    float angle = noise * 2.0 * PI;
    [loop] for (int k = 0; k < (int)samples; k++)
    {
        float t = (k + noise2) / samples;
        float a = angle + t * 7.0 * 2.0 * PI;
        float2 suv = uv + float2(cos(a), sin(a)) * (radiusPx * sqrt(t) + 1.0) * u_Screen.zw * 4.0;
        if (any(suv < 0.0) || any(suv > 1.0)) continue;
        float4 snd = t0_tex(suv);
        if (snd.w >= SKY_Z) continue;
        float3 d = viewPosition(suv, snd.w) - p;
        float dd = dot(d, d) + 1e-4;
        float3 dir = d * rsqrt(dd);
        float w = saturate(dot(n, dir)) * saturate(dot(snd.xyz, -dir)) * radius * radius / max(dd, 0.1 * radius * radius);
        sum += t1_texL(suv).rgb * w;
    }
    float fade = saturate(2.0 - p.z / (120.0 * u_Water.w));
    return float4(min(sum / samples * fade, 4.0), 1);
}

// GI history: t0 = this frame's GI, t1 = history (rgb, view z), t2 = half normal/depth,
// u_Pass0.x = history valid.
float4 PS_GITemporal(VSOut i) : SV_Target
{
    float2 uv = i.uv;
    float3 current = t0_tex(uv).rgb;
    float z = t2_tex(uv).w;
    if (u_Pass0.x < 0.5 || z >= SKY_Z) return float4(current, z);
    // The neighbourhood: its range clamps the history, its average stands in where there is none.
    float2 t = u_Screen.zw * 4.0;
    float3 lo = current, hi = current, avg = current;
    float avgW = 1.0;
    [unroll] for (int k = 0; k < 8; k++)
    {
        float2 o = float2(k == 0 || k == 4 || k == 5 ? 1.0 : (k == 1 || k == 6 || k == 7 ? -1.0 : 0.0),
                          k == 2 || k == 4 || k == 6 ? 1.0 : (k == 3 || k == 5 || k == 7 ? -1.0 : 0.0));
        float3 n = t0_tex(uv + o * t * 1.5).rgb;
        float w = exp(-abs(t2_tex(uv + o * t * 1.5).w - z) / (0.02 * z + 0.05));
        avg += n * w;
        avgW += w;
        lo = min(lo, n);
        hi = max(hi, n);
    }
    avg /= avgW;
    float prevZ;
    float2 prevUV = reproject(worldPosition(viewPosition(uv, z)), prevZ);
    // Moving things (the car, the camera fixed to it): the engine's motion vectors.
    if (u_Engine.w > 0.5)
    {
        float2 motion = t_motion.SampleLevel(g_point, uv, 0).xy;
        float2 moved = uv - motion;
        if (distance(moved, prevUV) * u_Screen.y > 2.0)
        {
            prevUV = moved;
            prevZ = z;
        }
    }
    if (any(prevUV < 0.0) || any(prevUV > 1.0)) return float4(avg, z);
    float4 history = t1_texL(prevUV);
    float error = abs(history.a - prevZ) / max(prevZ, 0.1);
    float weight = lerp(0.1, 1.0, smoothstep(0.03, 0.1, error));
    float3 margin = (hi - lo) * 0.25 + 0.01;
    history.rgb = clamp(history.rgb, lo - margin, hi + margin);
    return float4(lerp(history.rgb, avg, weight), z);
}

// EngineLightDraws (u_Mat.x): what the engine drew as light (engine_lights.cpp: the own light of its
// self-illuminated materials, what its additive draws added), in the HDR image's units. Nothing
// is guessed: floodlit grass, white paint and the sky's reflections aren't in it.
Texture2D t_engineLights : register(t17);

float3 engineLightsAt(float2 uv, float e)
{
    return min(max(t_engineLights.SampleLevel(g_point, uv, 0).rgb, 0.0), 50000.0) * e;
}

// ---------------------------------------------------------------------------------
// What the engine's light doesn't explain: lamps, neon, screens. Light maps can add ambient too:
// up to `room` times the engine's ambient counts as lighting. The sun's glint (on chrome, glass,
// the rails) is no light source: white light in the sun's mirror direction stays lighting, only
// clearly coloured light (neon) counts there.
//   rest = what is left after the engine's sun and ambient, nWorld/rd for the mirror direction.
// ---------------------------------------------------------------------------------
float3 emissiveOf(float3 rest, float3 albedo, float e, float3 nWorld, float3 rd)
{
    float3 room = 2.0 * e * (albedo * u_Ambient.rgb * 1.6 + 0.02 * luma(u_Ambient.rgb));
    float3 light = max(rest - room, 0.0);
    float peak = max(light.r, max(light.g, light.b));
    float sat = (peak - min(light.r, min(light.g, light.b))) / max(peak, 1e-4);
    float mirror = u_Engine2.x > 0.5 ? smoothstep(0.55, 0.9, dot(reflect(rd, nWorld), u_SunOut.yzw)) : 0.0;
    light *= 1.0 - mirror * (1.0 - smoothstep(0.55, 0.85, sat));
    // Reflections of the sky (car paint, glass) are as bright as neon but pale: neon is pure colour
    // (capture: neon rest saturation 0.8-1.0, the car's sky reflection 0.4). White lamps count in part.
    light *= lerp(0.3, 1.0, smoothstep(0.45, 0.8, sat));
    // On coloured paint the sky's reflection leaves the opposite colour behind (red paint: its red
    // goes to the lit part, cyan stays): light against the material's own colour is a reflection.
    float3 chromaA = albedo - luma(albedo);
    float3 chromaL = light - luma(light);
    float albedoSat = saturate(length(chromaA) / max(luma(albedo), 0.02) * 0.8);
    float against = saturate(-dot(chromaA, chromaL) * rsqrt(max(dot(chromaA, chromaA) * dot(chromaL, chromaL), 1e-10)));
    light *= 1.0 - against * albedoSat;
    // Light of the sun's own colour (the sunset's orange on rails and glass) is its reflection.
    float3 sunC = u_EngineSun.rgb - luma(u_EngineSun.rgb);
    float sunSat = saturate(length(sunC) / max(luma(u_EngineSun.rgb), 1e-3));
    float likeSun = dot(sunC, chromaL) * rsqrt(max(dot(sunC, sunC) * dot(chromaL, chromaL), 1e-10));
    if (u_Engine2.x > 0.5) light *= 1.0 - smoothstep(0.75, 0.95, likeSun) * sunSat * 0.9;
    return light;
}

// ---------------------------------------------------------------------------------
// Neon light spill (quarter res): coloured lights light up the surfaces around them.
//   out.rgb = light, out.a = view z
// ---------------------------------------------------------------------------------
// The light one pixel gives its surroundings (z: its view z, not the sky's; e: the exposure).
float3 spillLightAt(float2 suv, float z, float e)
{
    float3 c = engineColour(suv);
    float3 light;
    if (u_Mat.x > 0.5)
    {
        // EngineLightDraws: the sources are what the engine drew as light, each in its own
        // colour. White lamps light things too (white paint and glints are no source any
        // more), a little less than coloured ones, as in TMNF's EngineLights.
        light = min(engineLightsAt(suv, e), c);
        float lp = max(light.r, max(light.g, light.b));
        light *= lerp(0.6, 1.0, smoothstep(0.25, 0.6, (lp - min(light.r, min(light.g, light.b))) / max(lp, 1e-4)));
    }
    else
    {
        float3 albedo = u_Engine.y > 0.5 ? engineAlbedo(suv) : c;
        float3 n = surfaceNormal(suv, z);
        float3 sunPart, ambPart;
        float shadow;
        engineLight(suv, n, albedo, sunPart, ambPart, shadow);
        float3 rd = viewToWorldDir(normalize(viewPosition(suv, 1.0)));
        light = emissiveOf(max(c - sunPart - ambPart, 0.0), albedo, e, viewToWorldDir(n), rd);
        // Coloured light lights its surroundings most; white lamps a little (white is also
        // the sun's glint on chrome and glass).
        float peak = max(light.r, max(light.g, light.b));
        float sat = (peak - min(light.r, min(light.g, light.b))) / max(peak, 1e-4);
        light *= lerp(0.35, 1.0, smoothstep(0.3, 0.7, sat));
    }
    return min(light, 8.0);
}

// Quality below 2: four pixels of each 4x4 block, one in each corner of its middle.
float4 PS_SpillDown(VSOut i) : SV_Target
{
    float3 sum = 0, strongest = 0;
    float zmin = SKY_Z;
    float e = u_Misc.x > 0.5 ? 1.0 : engineExposure();
    [unroll] for (int k = 0; k < 4; k++)
    {
        float2 suv = i.uv + (float2(k & 1, k >> 1) * 2.0 - 1.0) * u_Screen.zw;
        float z = engineZ(suv);
        if (z >= SKY_Z) continue;
        float3 light = spillLightAt(suv, z, e);
        sum += light;
        strongest = max(strongest, light);
        zmin = min(zmin, z);
    }
    return float4(lerp(sum * 0.25, strongest, 0.5), zmin);
}

// Quality 2 (TMNF's PS_SpillSource): the spill's sources pixel by pixel (full res), taken down by
// PS_SpillDownSource. PS_SpillDown reads 4 of the 16 pixels of its block: far away a neon strip is
// 1-2 px high and was seen or not by where it fell in the block, so the blue light on the wall next
// to it pulsed as the camera crept towards it.
//   out.rgb = light, out.a = its view z times r+g+b (a bilinear tap of it over r+g+b of the tap's
//   light: the depth of the light in those 2x2 pixels, without a read of the depth buffer)
float4 PS_SpillSource(VSOut i) : SV_Target
{
    // EngineLightDraws: where the engine drew no light there is none (the same 0, without the
    // reads below, most of what four times PS_SpillDown's pixels cost).
    [branch] if (u_Mat.x > 0.5 && !any(t_engineLights.SampleLevel(g_point, i.uv, 0).rgb > 0.0)) return 0;
    float z = engineZ(i.uv);
    if (z >= SKY_Z) return 0;
    float e = u_Misc.x > 0.5 ? 1.0 : engineExposure();
    float3 light = spillLightAt(i.uv, z, e);
    // At most 24 * 2000 in a half float (PS_SpillBlur takes no more than 2000 m either).
    return float4(light, dot(light, 1.0) * min(z, 2000.0));
}

// The sources found above to quarter res: t0 = them (bilinear: each tap the mean of 2x2 pixels).
// Half the block's mean (its four taps), half the brightest 2x2 over the block and half of each
// neighbour's, by a tent (1 at 1 px from the centre, 0.5 at 3 px: the two blocks that see a 2x2
// weigh it 1.5 together wherever it is), so a strip crossing from one block to the next hands its
// light over instead of lighting both or switching. Neighbours' light only from about the block's
// depth: a strip in front gives the background behind it no light. As TMNF's PS_SpillDownSource.
float4 PS_SpillDownSource(VSOut i) : SV_Target
{
    float3 sum = 0, strongest = 0;
    float zmin = SKY_Z;
    [unroll] for (int k = 0; k < 4; k++)
    {
        float2 suv = i.uv + (float2(k & 1, k >> 1) * 2.0 - 1.0) * u_Screen.zw;
        float3 light = t0_texL(suv).rgb;
        sum += light;
        strongest = max(strongest, light);
        zmin = min(zmin, engineZ(suv));
    }
    float zc = min(zmin, 2000.0); // as the light's depth in out.a above
    [unroll] for (int y = 0; y < 4; y++)
    {
        [unroll] for (int x = 0; x < 4; x++)
        {
            float2 d = float2(x, y) * 2.0 - 3.0;
            if (abs(d.x) < 2.0 && abs(d.y) < 2.0) continue; // the block's own, above
            float2 suv = i.uv + d * u_Screen.zw;
            float2 w = abs(d) < 2.0 ? 1.0 : 0.5;
            float4 s = t0_texL(suv);
            float z = s.a / max(dot(s.rgb, 1.0), 1e-6);
            strongest = max(strongest, s.rgb * (w.x * w.y * exp(-abs(z - zc) / (0.25 * zc + 0.5))));
        }
    }
    return float4(lerp(sum * 0.25, strongest, 0.5), zmin);
}

// t0 = light buffer, u_Pass0.xy = direction * texel. Radius scales with 1/z (about 3 m).
float4 PS_SpillBlur(VSOut i) : SV_Target
{
    float4 centre = t0_tex(i.uv);
    float z = min(centre.a, 2000.0);
    float pxPerMetre = abs(u_Proj.y) * u_Screen.y * 0.25 * 0.5 / z;
    float stepPx = clamp(3.0 * pxPerMetre / 6.0, 1.6, 12.0);
    float3 sum = 0;
    [unroll] for (int k = -6; k <= 6; k++)
    {
        float4 s = t0_texL(i.uv + u_Pass0.xy * k * stepPx);
        float w = exp(-k * k / 18.0) * exp(-abs(s.a - centre.a) / (0.25 * z + 0.5));
        sum += s.rgb * w;
    }
    return float4(sum / 6.4, centre.a);
}

// The spill over frames (TMNF's PS_SpillTemporal): t0 = this frame's (blurred, view z in a),
// t1 = the last result, u_Pass0.x = history valid. Each frame finds its sources anew in a
// quarter-res image: a strip that crosses a texel edge, or the car passing in front of it, switched
// the light on the wall next to it on and off from one frame to the next. Averaged over about four
// frames where the history is the same surface; it may only differ from this frame's light by a
// third, so a light that goes (or moves with a car) leaves no trail. A still image comes out as before.
float4 PS_SpillTemporal(VSOut i) : SV_Target
{
    float2 uv = i.uv;
    float4 current = t0_tex(uv);
    float z = current.a;
    if (u_Pass0.x < 0.5 || z >= SKY_Z) return current;
    float prevZ;
    float2 prevUV = reproject(worldPosition(viewPosition(uv, z)), prevZ);
    // Moving things (the car, the camera fixed to it): the engine's motion vectors, as PS_GITemporal.
    if (u_Engine.w > 0.5)
    {
        float2 motion = t_motion.SampleLevel(g_point, uv, 0).xy;
        float2 moved = uv - motion;
        if (distance(moved, prevUV) * u_Screen.y > 2.0)
        {
            prevUV = moved;
            prevZ = z;
        }
    }
    if (any(prevUV < 0.0) || any(prevUV > 1.0)) return current;
    float4 history = t1_texL(prevUV);
    float error = abs(history.a - prevZ) / max(prevZ, 0.1);
    float weight = lerp(0.3, 1.0, smoothstep(0.04, 0.12, error));
    // As far as this frame's neighbourhood reaches, and a third of its light around that.
    float2 t = u_Screen.zw * 4.0 * 1.5; // quarter res
    float3 lo = current.rgb, hi = current.rgb;
    [unroll] for (int k = 0; k < 4; k++)
    {
        float2 o = k == 0 ? float2(t.x, 0) : (k == 1 ? float2(-t.x, 0) : (k == 2 ? float2(0, t.y) : float2(0, -t.y)));
        float3 n = t0_tex(uv + o).rgb;
        lo = min(lo, n);
        hi = max(hi, n);
    }
    float3 margin = (hi - lo) * 0.25 + current.rgb * 0.33 + 0.002;
    history.rgb = clamp(history.rgb, lo - margin, hi + margin);
    return float4(lerp(history.rgb, current.rgb, weight), z);
}

// ---------------------------------------------------------------------------------
// Lighting composite (full res): the result, display-linear HDR.
//   t0 = AO/contact shadow (half, blurred), t1 = half normal/depth, t2 = GI (quarter),
//   t3 = custom sky (full, from sky.hlsl), t4 = sky average (1x1), t5 = clouds (half),
//   t6 = neon light (quarter), t7 = reflections (half)
//   u_Pass0: x = sky texture present, y = sky average present, z = clouds present, w = reflections present
// ---------------------------------------------------------------------------------
float3 upsampleOcclusion(float2 uv, float z, float3 n)
{
    float2 halfTexel = u_Screen.zw * 2.0;
    float2 base = (floor(uv / halfTexel - 0.5) + 0.5) * halfTexel;
    float3 sum = 0;
    float wsum = 0;
    [unroll] for (int j = 0; j < 2; j++)
    {
        [unroll] for (int k = 0; k < 2; k++)
        {
            float2 suv = base + float2(k, j) * halfTexel;
            float4 nd = t1_tex(suv);
            float2 f = 1.0 - abs(uv - suv) / halfTexel;
            float w = max(f.x * f.y, 0.001);
            w *= exp(-abs(nd.w - z) / (0.03 * z + 0.05));
            w *= pow(saturate(dot(nd.xyz, n)), 8.0) + 0.002;
            sum += t0_tex(suv).rgb * w;
            wsum += w;
        }
    }
    return wsum > 1e-4 ? sum / wsum : 1.0;
}

float3 upsampleGI(float2 uv, float z, float3 n)
{
    float2 texel = u_Screen.zw * 4.0;
    float2 base = (floor(uv / texel - 0.5) + 0.5) * texel;
    float3 sum = 0;
    float wsum = 0;
    [unroll] for (int j = 0; j < 2; j++)
    {
        [unroll] for (int k = 0; k < 2; k++)
        {
            float2 suv = base + float2(k, j) * texel;
            float4 nd = t1_tex(suv);
            float2 f = 1.0 - abs(uv - suv) / texel;
            float w = max(f.x * f.y, 0.001);
            w *= exp(-abs(nd.w - z) / (0.03 * z + 0.05));
            w *= pow(saturate(dot(nd.xyz, n)), 8.0) + 0.002;
            sum += t2_tex(suv).rgb * w;
            wsum += w;
        }
    }
    return wsum > 1e-4 ? sum / wsum : 0.0;
}

float3 upsampleSpill(float2 uv, float z)
{
    float2 t = u_Screen.zw * 4.0;
    float3 sum = 0;
    float wsum = 0.0;
    [unroll] for (int k = 0; k < 4; k++)
    {
        float2 o = float2(k & 1 ? 0.5 : -0.5, k & 2 ? 0.5 : -0.5) * t;
        float4 s = t6_texL(uv + o);
        float w = exp(-abs(s.a - z) / (0.06 * z + 0.15));
        sum += s.rgb * w;
        wsum += w;
    }
    return sum / max(wsum, 0.5);
}

// The colour of the haze: the sky near the horizon (sky average), else the engine's fog colour.
float4 hazeColour()
{
    float e = u_Misc.x > 0.5 ? 1.0 : engineExposure();
    float3 fog = u_Fog.rgb * e;
    float4 h = float4(luma(fog) > 1e-4 ? fog : u_SkyColor.rgb * 0.6, 0.5);
    if (u_Pass0.y > 0.5) h = t4_tex(float2(0.5, 0.5));
    return h;
}

// In-scattered sun light from the volumetric pass (volumetric.hlsl): dark gaps where shadows cross
// the haze, bright shafts in between. Returns (extra light, lit fraction for the regular haze).
float4 volumetricLight(float2 uv, float3 rd, float daylight)
{
    float4 r = float4(0, 0, 0, 1);
    if (u_Volume.x > 0.0 && u_Pass1.x > 0.5)
    {
        float2 v = g_volume.SampleLevel(g_linear, uv, 0).rg;
        float mu = dot(rd, u_SunWorld.xyz);
        float phase = henyeyGreenstein(mu, 0.6) * 0.6 + 0.05;
        float haze = 1.0 - exp(-v.y * u_Volume.y * (u_Atmo.x * 0.0009 + 0.0015) * 3.0);
        r = float4(u_SunColor.rgb * tmnfScale() * daylight * phase * haze * u_Volume.x, lerp(1.0, v.x, saturate(u_Volume.x)));
    }
    return r;
}

// blackHoleMoon: the BlackHoleMoon variant (PS_LightingMoon, effects.cpp picks it while the
// option acts); PS_Lighting is compiled without it, so with the option off nothing changes.
float4 lightingPass(VSOut i, bool blackHoleMoon)
{
    float2 uv = i.uv;
    float3 c = engineColour(uv);
    float z = engineZ(uv);
    float3 rdView = normalize(viewPosition(uv, 1.0));
    float3 rd = viewToWorldDir(rdView);
    float daylight = u_SunWorld.w;
    float night = u_Sky.y;
    float4 skyAvg = hazeColour();
    int debug = (int)(u_Post.w + 0.5);

    if (z >= SKY_Z)
    {
        if (debug >= 1 && debug <= 4) return float4(0, 0, 0, 1);
        c = skyPixel(uv, rd, c, skyAvg, daylight, night);
        if (u_SunView.w > 0.5) c += volumetricLight(uv, rd, daylight).rgb;
        return float4(weatherAir(uv, rd, SKY_Z, c, skyAvg, 0.0, float3(0, 1, 0)), 1);
    }

    float e = u_Misc.x > 0.5 ? 1.0 : engineExposure();
    float3 n = surfaceNormal(uv, z);
    float3 nWorld = viewToWorldDir(n);
    float3 p = viewPosition(uv, z);
    float dist = length(p);
    float3 albedo = u_Engine.y > 0.5 ? engineAlbedo(uv) : c;

    // The engine's light, taken apart. With every effect at zero the parts add up to the
    // engine's image exactly.
    float3 sunPart, ambPart;
    float engineShadow;
    engineLight(uv, n, albedo, sunPart, ambPart, engineShadow);
    if (u_Engine.z < 0.5) // no light mask: the lit image as it is
    {
        sunPart = 0;
        ambPart = 0;
        engineShadow = 1;
    }
    // Where the estimate exceeds the image, the sun gives way: the ambient part (the light mask's,
    // the same in sunlight and shade) is the reliable one, the sun's is often far too big (a low
    // sun, the clouds' shadows). Cutting both by the same factor, or the sun's first, left less
    // ambient in sunlight than in the shade: with the sun taken out under a night sky, shadows
    // came out brighter than the ground around them.
    // EngineLightDraws: what the engine drew as light is light, not surface (no guess); the
    // engine's sun and ambient take only what is left of the pixel.
    const bool engineLit = u_Mat.x > 0.5;
    float3 known = 0;
    if (engineLit)
    {
        known = min(engineLightsAt(uv, e), c);
        ambPart = min(ambPart, c - known);
        sunPart = min(sunPart, c - known - ambPart);
    }
    else
    {
        ambPart = min(ambPart, c);
        sunPart = min(sunPart, c - ambPart);
    }
    float3 rest = c - sunPart - ambPart;
    float3 emissive = engineLit ? known : emissiveOf(rest, albedo, e, nWorld, rd);
    float3 restLight = rest - emissive; // light maps, local lights, reflections
    // The sun's glint (its mirror image on metal and glass) is no light map: when a night sky takes
    // the sun out, it goes too. It stayed at full strength on the darkened surfaces: white spots
    // on the golden sculptures under the black hole (captures 020/021). The glint is the light in
    // the sun's mirror direction above the surface's own diffuse light, of the sun's hue; it is
    // squeezed to about that light. Both shares (lighting, light sources) come down by the same
    // factor, so the colour stays and no edge shows where emissiveOf counts the light differently
    // (taking it out of one share left grey holes with hard edges in the gold). On night maps the
    // moon's glint the same (it stays, but blew out on metal: capture 025). Off with
    // CleanHighlights (as in 1.4.0). With EngineLightDraws the light sources are known: the glint
    // is looked for in the rest only, and only the rest comes down.
    if ((u_SunOut.x > 0.0 || u_Engine2.x < -0.5) && abs(u_Engine2.x) > 0.5 && u_Engine2.w > 0.5)
    {
        float3 glintRest = engineLit ? restLight : rest;
        float3 sunC = max(u_EngineSun.rgb, 1e-4);
        float level = max(luma(sunPart + ambPart), 1e-4);
        float3 above = max(glintRest - sunPart - ambPart, 0.0);
        float mirror = smoothstep(0.55, 0.9, dot(reflect(rd, nWorld), u_SunOut.yzw));
        // The glint: the most of the sun's colour that fits in that light (none in the gold
        // floodlight light). Light purer than the sun (neon: blue neon under a blue moon) and
        // white light (lamps, screens) stay; under a white sun only white light counts.
        float3 glint = sunC * min(above.r / sunC.r, min(above.g / sunC.g, above.b / sunC.b));
        float peak = max(above.r, max(above.g, above.b));
        float sat = (peak - min(above.r, min(above.g, above.b))) / max(peak, 1e-4);
        float sunPeak = max(sunC.r, max(sunC.g, sunC.b));
        float sunSat = (sunPeak - min(sunC.r, min(sunC.g, sunC.b))) / sunPeak;
        float hue = smoothstep(sunSat * 0.1, sunSat * 0.3, sat) * (1.0 - smoothstep(sunSat + 0.1, sunSat + 0.25, sat));
        float colour = lerp(1.0 - smoothstep(0.55, 0.85, sat), hue, saturate(sunSat * 5.0));
        float squeeze = 1.0 - 1.0 / (1.0 + luma(glint) / level);
        float cut = luma(glint) * squeeze * mirror * colour * (u_Engine2.x < -0.5 ? 1.0 : saturate(u_SunOut.x));
        float keep = 1.0 - cut / max(luma(glintRest), 1e-4);
        if (!engineLit) emissive *= keep;
        restLight *= keep;
    }

    float3 occ = upsampleOcclusion(uv, z, n);
    float ao = lerp(1.0, occ.r, u_Light.x);
    float sunVis = lerp(1.0, occ.g, saturate(u_Light.z));

    Surface surf;
    surf.uv = uv;
    surf.pixel = i.pos.xy;
    surf.p = p;
    surf.n = n;
    surf.nWorld = nWorld;
    surf.world = worldPosition(p);
    surf.rd = rd;
    surf.dist = dist;
    surf.z = z;
    surf.albedo = albedo;
    surf.sunShadow = engineShadow * sunVis;
    surf.ao = ao;

    // Sun: contact shadows, the preset's warmth; it goes under a night sky (the moon stays where
    // the sun was, cold and dim).
    float3 sunTint = u_SunColor.rgb / max(luma(u_SunColor.rgb), 1e-3);
    float3 skyTint = u_SkyColor.rgb / max(luma(u_SkyColor.rgb), 1e-3);
    // The engine lights with 2 x its cloud factor (Block_DefReadP1_p: between its CloudsX2min and
    // CloudsX2max by the cloud texture, 0.3-0.63), engineLight with 2 alone: its sun is about
    // twice the real one (captures 022/026: 1.6-2.2 x the step at the shadows' edges). Taking all
    // of it out under a night sky took the light maps' light as well: lit ground came out darker
    // than its shadows (capture 026, the car's shadow a light silhouette). Only the sun with the
    // darkest cloud factor goes, so a lit area can't end up below its shadowed neighbours; the
    // rest stays as light-map light. With CleanHighlights.
    if (u_SunOut.x > 0.0 && u_Engine2.w > 0.5)
    {
        float3 factor = u_EngineClouds.w > 0.5 ? u_EngineClouds.rgb : 0.3;
        float3 extra = sunPart * (1.0 - saturate(factor)) * saturate(u_SunOut.x);
        sunPart -= extra;
        restLight += extra;
    }
    float3 sun = sunPart * sunVis * lerp(float3(1, 1, 1), sunTint, u_SunColor.w * 0.35);
    float3 moon = sunPart * sunVis * float3(0.35, 0.5, 0.85) * 0.05;
    sun = lerp(sun, moon, saturate(u_SunOut.x));
    // BlackHoleMoon (u_Moon.x: strength): on a night map under the black hole the engine's moon
    // makes way for the black hole's light. Its glint (blue on chrome and the ring sculptures) is
    // rebuilt with the engine's own formula (Block_DefReadP1_p: light x N.L x shadow x (N.H)^n x n
    // x MSpecular.x^2 x SpecScale x the light's w, n = MSpecular.w x SpecMaxExp + 1, all x 2 x its
    // cloud factor) and taken out of the rest; its diffuse light (sunPart) goes. The black hole then
    // lights with the same formulas from its own direction, in its warm colour, as bright as the
    // moon was. Its shadows: the contact shadows toward it; the engine's shadow map is the moon's
    // and counts only as far as the two directions agree (no long shadows from the black hole).
    float3 moonGlint = 0;
    if (blackHoleMoon && u_Moon.x > 0.0)
    {
        float4 spec = t_specular.SampleLevel(g_point, uv, 0);
        float gloss = spec.w * u_Moon.y + 1.0;
        float specAmount = spec.x * spec.x * u_Moon.z;
        float3 toEye = -rd;
        float3 L = u_SunOut.yzw;
        float cloud = u_Moon.w;
        float nl = saturate(dot(nWorld, L));
        float nh = saturate(dot(nWorld, normalize(toEye + L)));
        moonGlint = 2.0 * e * cloud * u_EngineSun.rgb * (nl * engineShadow * pow(max(nh, 1e-6), gloss) * gloss * specAmount);
        // Out of the rest as a whole colour, as much of it as fits: clamping each channel took the
        // warm light-map light along where the estimate was too big (red gone under a blue glint).
        float3 restPos = max(restLight, 0.0);
        float3 g = max(moonGlint, 1e-6);
        float fit = saturate(min(restPos.r / g.r, min(restPos.g / g.g, restPos.b / g.b)));
        restLight -= moonGlint * fit;
        if (!engineLit)
        {
            float3 left = moonGlint * (1.0 - fit);
            float3 em = max(emissive, 0.0);
            emissive -= left * saturate(min(em.r / max(left.r, 1e-6), min(em.g / max(left.g, 1e-6), em.b / max(left.b, 1e-6))));
        }
        // The moon's diffuse light goes whole (sun = the black hole's below). Unlike the day sun
        // under a night sky (only the darkest cloud factor's part, see above), on the night maps
        // the estimate is the moon's light: with only that part out the car's moon shadow stayed
        // at half strength on the road, with all of it out the road is even, no light silhouette
        // (capture 030); the white ring sculpture shows its own red and gold again (capture 025).

        float3 H = u_SunWorld.xyz; // the black hole (effects.cpp: the effects' light)
        float rise = smoothstep(-0.05, 0.08, H.y);
        float agree = smoothstep(0.75, 0.97, dot(H, L));
        float vis = sunVis * lerp(1.0, engineShadow, agree);
        float3 holeLight = u_SunColor.rgb / max(luma(u_SunColor.rgb), 1e-3) * luma(u_EngineSun.rgb) * (u_Moon.x * rise);
        float hl = saturate(dot(nWorld, H)) * vis;
        float hh = saturate(dot(nWorld, normalize(toEye + H)));
        sun = 2.0 * e * holeLight * hl * (albedo + cloud * pow(max(hh, 1e-6), gloss) * gloss * specAmount);
        surf.sunShadow = vis;
    }
    // Ambient, light maps and reflections: occlusion, the sky's tint (more in shadow).
    float shade = 1.0 - saturate(engineShadow);
    float3 ambient = (ambPart + restLight) * ao * lerp(float3(1, 1, 1), skyTint, u_SkyColor.w * (0.15 + 0.25 * shade));
    // Bounce light: albedo times the light that arrives.
    if (u_Volume.z > 0.0) ambient += albedo * upsampleGI(uv, z, n) * u_Volume.z * 1.6 * lerp(0.5, 1.0, occ.r);
    // Real night (GameNight) under a night sky over a day or sunset map: TMNF had the game light
    // the map at midnight. The engine's time of day can't be changed from here, so its sky light,
    // light maps, reflections and bounce come down to moonlight, cool; lamps and neon stay. The
    // night presets were made on that dark picture (they brighten it again with their exposure).
    // On a night map the light maps' light is the lamps' (the night itself is dark there): what they
    // light brightly (the floodlights' pools on the road, the lit stands) keeps most of its light
    // under the night's darkening below, as on Forever (tmvs.hlsl: lamp). It went with everything
    // else: at Night depth 1 (the night presets at Extreme) the floodlit track came down to a fifth,
    // only the lamps themselves still shone. Taken before the lights-out below, so Floodlights under
    // 1 still turns that light down with the lamps.
    float lampLit = 0.0;
    if (night > 0.0 && u_Light2.y < -0.5) lampLit = smoothstep(0.1, 0.45, luma(restLight * ao)) * 0.8;
    float realNight = saturate(u_SunOut.x) * u_Mat.y;
    ambient *= lerp(float3(1, 1, 1), float3(0.06, 0.075, 0.11), realNight);
    // Neon light: what the lamps and neon cast on their surroundings.
    if (u_Light2.x > 0.0)
        ambient += albedo * upsampleSpill(uv, z) * u_Light2.x * 3.0 * lerp(1.0, 2.0, saturate(dist / 120.0)) * ao;
    // Light sources: as bright as the engine drew them, the preset's highlight boost on top;
    // Floodlights (u_Lights.x) turns them down or off (Horror).
    float3 glow = emissive * (lerp(1.0, u_Rays.w / 3.5, 0.5) * u_Lights.x);

    weatherSurface(surf, sun, ambient, glow);
    float3 lit = weatherReflect(surf, sun + ambient, skyAvg);

    // Day-for-night: darker, cooler, less saturated - but lights keep glowing.
    float3 unlit = lit;
    lit = lerp(lit, luma(lit) * float3(0.55, 0.72, 1.0), night * 0.55 * (1.0 - lampLit)) * lerp(lerp(1.0, 0.16, night), 1.0, lampLit);

    // Aerial perspective: exponential height fog lit by the sky and the sun.
    float density = (u_Atmo.x * 0.0009 + u_Snow.x * 0.005) * u_Sky3.w;
    float falloff = max(u_Atmo.y * 0.012, 1e-4);
    float camY = u_UpView.w;
    float rdy = rd.y;
    float fogAmount = abs(rdy) > 1e-4 ? density * exp(-camY * falloff) * (1.0 - exp(-dist * rdy * falloff)) / (rdy * falloff)
                                      : density * exp(-camY * falloff) * dist;
    fogAmount = saturate(1.0 - exp(-max(fogAmount, 0.0)));
    lit += skyLightOnScene(unlit, nWorld, rd, fogAmount);
    // The preset's colours are in TMNF's units, the sky average already in ours (tmnfScale, sky.hlsli).
    float3 fogColour = lerp(u_SkyColor.rgb * tmnfScale() * 0.7 * (0.3 + 0.7 * daylight), skyAvg.rgb, skyAvg.a * 0.75);
    float4 volume = volumetricLight(uv, rd, daylight);
    if (u_SunView.w > 0.5) fogColour += sunScatter(rd, u_Atmo.z * 0.6) * tmnfScale() * daylight * volume.a;
    fogColour *= lerp(1.0, 0.2, night);
    float3 result = lerp(lit, fogColour, fogAmount) + glow * (1.0 - 0.6 * fogAmount);
    if (u_SunView.w > 0.5) result += volume.rgb;
    result = weatherAir(uv, rd, dist, result, skyAvg, fogAmount, nWorld);

    if (debug == 1) return float4(pow(saturate(1.0 - dist / 500.0), 2.0).xxx, 1);
    if (debug == 2) return float4(nWorld * 0.5 + 0.5, 1);
    if (debug == 3) return float4(occ.rrr, 1);
    if (debug == 4) return float4(occ.ggg * engineShadow, 1);
    if (debug == 9) return float4(sunPart, 1);
    if (debug == 10) return float4(ambPart, 1);
    if (debug == 11) return float4(rest, 1);
    if (debug == 12) return float4(emissive, 1);
    if (blackHoleMoon && debug == 13) return float4(moonGlint, 1); // BlackHoleMoon: the engine's moon glint as rebuilt
    if (debug == 25) return float4(u_Pass1.x > 0.5 ? g_volume.SampleLevel(g_linear, uv, 0).rgg : float3(0.5, 0, 0.5), 1);
    return float4(result, 1);
}

float4 PS_Lighting(VSOut i) : SV_Target
{
    return lightingPass(i, false);
}

float4 PS_LightingMoon(VSOut i) : SV_Target
{
    return lightingPass(i, true);
}
