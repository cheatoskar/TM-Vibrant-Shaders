// TMVS FXAA 3.11 (shaders/tmvs.hlsl:4913-4997 PS_FXAA, line for line), slot after-scene.
// inputs: display (sRGB values with their luma in alpha, rgba8unorm like TMVS' m_ldr, src/pipeline.cpp:299) -> aa.
// TMVS runs it only when its edge smoothing is FXAA (src/pipeline.cpp:4349-4351, 4371-4382): AntiAliasing on and SMAA
// off. A pack pass always runs, so otherwise it copies its input (the next pass reads "aa" either way).
// Sampling as TMVS' s0: bilinear, clamp (src/pipeline.cpp:513-523, bind(..., true)); the host's sampler is the same.
@group(1) @binding(0) var src_tex: texture_2d<f32>;

fn tap(uv: vec2<f32>) -> vec4<f32> {
    return textureSampleLevel(src_tex, samp, uv, 0.0);
}

// TMVS' edge smoothing switch: applyAntiAliasing (src/plugin.cpp:6206, settings.h:262-276: FXAA = AntiAliasing >= 1);
// off where MSAA drew the camera's edges (plugin.cpp:6213, frame.mode.y = samples of the host's main pass) and in the
// video export with several samples per frame (plugin.cpp:6292, frame.mode.z); off before TAA with its jitter
// (src/pipeline.cpp:4349, TAANoFXAA: on in TMVS, settings.h:96 and :270; not a pack param).
fn edge_aa() -> bool {
    return params.AntiAliasing >= 1 && params.FXAA != 0 && frame.mode.y < 1.5 && frame.mode.z < 1.5
        && !(params.TAA != 0 && params.TAAJitter != 0);
}

@fragment
fn fs_main(in: VsOut) -> @location(0) vec4<f32> {
    var uv = in.uv;
    let t = frame.size.zw;
    let rgbyM = tap(uv);
    // FXAA when the edge smoothing runs and SMAA does not take its place (src/pipeline.cpp:4350-4351).
    if (!edge_aa() || params.SMAA != 0) {
        return rgbyM;
    }
    let lumaM = rgbyM.w;
    var lumaS = tap(uv + vec2<f32>(0.0, t.y)).w;
    var lumaE = tap(uv + vec2<f32>(t.x, 0.0)).w;
    var lumaN = tap(uv - vec2<f32>(0.0, t.y)).w;
    var lumaW = tap(uv - vec2<f32>(t.x, 0.0)).w;
    let maxSM = max(lumaS, lumaM);
    let minSM = min(lumaS, lumaM);
    let maxESM = max(lumaE, maxSM);
    let minESM = min(lumaE, minSM);
    let maxWN = max(lumaN, lumaW);
    let minWN = min(lumaN, lumaW);
    let rangeMax = max(maxWN, maxESM);
    let rangeMin = min(minWN, minESM);
    let range = rangeMax - rangeMin;
    if (range < max(0.0312, rangeMax * 0.125)) {
        return rgbyM;
    }

    let lumaNW = tap(uv + vec2<f32>(-t.x, -t.y)).w;
    let lumaSE = tap(uv + vec2<f32>(t.x, t.y)).w;
    let lumaNE = tap(uv + vec2<f32>(t.x, -t.y)).w;
    let lumaSW = tap(uv + vec2<f32>(-t.x, t.y)).w;
    let lumaNS = lumaN + lumaS;
    let lumaWE = lumaW + lumaE;
    let subpixRcpRange = 1.0 / range;
    let subpixNSWE = lumaNS + lumaWE;
    let edgeHorz1 = -2.0 * lumaM + lumaNS;
    let edgeVert1 = -2.0 * lumaM + lumaWE;
    let lumaNESE = lumaNE + lumaSE;
    let lumaNWNE = lumaNW + lumaNE;
    let edgeHorz2 = -2.0 * lumaE + lumaNESE;
    let edgeVert2 = -2.0 * lumaN + lumaNWNE;
    let lumaNWSW = lumaNW + lumaSW;
    let lumaSWSE = lumaSW + lumaSE;
    let edgeHorz4 = abs(edgeHorz1) * 2.0 + abs(edgeHorz2);
    let edgeVert4 = abs(edgeVert1) * 2.0 + abs(edgeVert2);
    let edgeHorz3 = -2.0 * lumaW + lumaNWSW;
    let edgeVert3 = -2.0 * lumaS + lumaSWSE;
    let edgeHorz = abs(edgeHorz3) + edgeHorz4;
    let edgeVert = abs(edgeVert3) + edgeVert4;
    let subpixNWSWNESE = lumaNWSW + lumaNESE;
    var lengthSign = t.x;
    let horzSpan = edgeHorz >= edgeVert;
    let subpixA = subpixNSWE * 2.0 + subpixNWSWNESE;
    if (!horzSpan) {
        lumaN = lumaW;
        lumaS = lumaE;
    } else {
        lengthSign = t.y;
    }
    let subpixB = (subpixA * (1.0 / 12.0)) - lumaM;
    let gradientN = lumaN - lumaM;
    let gradientS = lumaS - lumaM;
    var lumaNN = lumaN + lumaM;
    let lumaSS = lumaS + lumaM;
    let pairN = abs(gradientN) >= abs(gradientS);
    let gradient = max(abs(gradientN), abs(gradientS));
    if (pairN) {
        lengthSign = -lengthSign;
    }
    let subpixC = saturate(abs(subpixB) * subpixRcpRange);
    var posB = uv;
    let offNP = select(vec2<f32>(0.0, t.y), vec2<f32>(t.x, 0.0), horzSpan);
    if (!horzSpan) {
        posB.x += lengthSign * 0.5;
    } else {
        posB.y += lengthSign * 0.5;
    }
    var posN = posB - offNP;
    var posP = posB + offNP;
    let subpixD = -2.0 * subpixC + 3.0;
    var lumaEndN = tap(posN).w;
    let subpixE = subpixC * subpixC;
    var lumaEndP = tap(posP).w;
    if (!pairN) {
        lumaNN = lumaSS;
    }
    let gradientScaled = gradient * 0.25;
    let lumaMM = lumaM - lumaNN * 0.5;
    let subpixF = subpixD * subpixE;
    let lumaMLTZero = lumaMM < 0.0;
    lumaEndN -= lumaNN * 0.5;
    lumaEndP -= lumaNN * 0.5;
    var doneN = abs(lumaEndN) >= gradientScaled;
    var doneP = abs(lumaEndP) >= gradientScaled;
    let steps = array<f32, 10>(1.0, 1.5, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0, 8.0, 8.0);
    for (var i = 1; i < 10 && !(doneN && doneP); i++) {
        if (!doneN) {
            posN -= offNP * steps[i];
            lumaEndN = tap(posN).w - lumaNN * 0.5;
            doneN = abs(lumaEndN) >= gradientScaled;
        }
        if (!doneP) {
            posP += offNP * steps[i];
            lumaEndP = tap(posP).w - lumaNN * 0.5;
            doneP = abs(lumaEndP) >= gradientScaled;
        }
    }
    let dstN = select(uv.y - posN.y, uv.x - posN.x, horzSpan);
    let dstP = select(posP.y - uv.y, posP.x - uv.x, horzSpan);
    let goodSpanN = (lumaEndN < 0.0) != lumaMLTZero;
    let spanLength = dstP + dstN;
    let goodSpanP = (lumaEndP < 0.0) != lumaMLTZero;
    let spanLengthRcp = 1.0 / spanLength;
    let directionN = dstN < dstP;
    let dst = min(dstN, dstP);
    let goodSpan = select(goodSpanP, goodSpanN, directionN);
    let subpixG = subpixF * subpixF;
    let pixelOffset = (dst * (-spanLengthRcp)) + 0.5;
    let subpixH = subpixG * 0.75;
    let pixelOffsetGood = select(0.0, pixelOffset, goodSpan);
    let pixelOffsetSubpix = max(pixelOffsetGood, subpixH);
    if (!horzSpan) {
        uv.x += pixelOffsetSubpix * lengthSign;
    } else {
        uv.y += pixelOffsetSubpix * lengthSign;
    }
    return vec4<f32>(tap(uv).rgb, lumaM);
}
