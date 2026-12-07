// TM Vibrant Shaders for ManiaPlanet: Anti-aliasing On, SMAA 1x at its highest quality on the
// finished image before the interface (smaa11.cpp, in the renderer's finishing pass). The TMNF mod's
// SMAA (shaders/tmvs.hlsl PS_Smaa*, Jimenez et al., MIT licence, shaders/SMAA.hlsl as published),
// here through SMAA's own Direct3D 10 path with the renderer's samplers (s0 linear, s1 point).
//
// Per frame: PS_SmaaEdges (the image read as stored, gamma) -> edges (RG8, cleared first: no edge
// is discarded) -> PS_SmaaWeights (with the area and search textures) -> PS_SmaaBlend (the image
// read as sRGB where its format has one: blended in linear light, written back as sRGB).
// entries: PS_SmaaEdges:ps_4_0 PS_SmaaWeights:ps_4_0 PS_SmaaBlend:ps_4_0

cbuffer SmaaParams : register(b0)
{
    float4 g_metrics; // 1 / width, 1 / height, width, height
    float4 g_split;   // x: the compare split's game side (look.split: > 0 left of it, < 0 right of it, 0 none)
};

SamplerState g_linear : register(s0);
SamplerState g_point : register(s1);

#define SMAA_CUSTOM_SL
#define SMAA_RT_METRICS g_metrics
#define SMAA_PRESET_ULTRA // threshold 0.05, 32 search steps, diagonals 16, corners: its best quality (as in TMNF)
#define SMAATexture2D(tex) Texture2D tex
#define SMAATexturePass2D(tex) tex
#define SMAASampleLevelZero(tex, coord) tex.SampleLevel(g_linear, coord, 0)
#define SMAASampleLevelZeroPoint(tex, coord) tex.SampleLevel(g_point, coord, 0)
#define SMAASampleLevelZeroOffset(tex, coord, offset) tex.SampleLevel(g_linear, coord, 0, offset)
#define SMAASample(tex, coord) tex.Sample(g_linear, coord)
#define SMAASamplePoint(tex, coord) tex.Sample(g_point, coord)
#define SMAASampleOffset(tex, coord, offset) tex.Sample(g_linear, coord, offset)
#define SMAA_FLATTEN [flatten]
#define SMAA_BRANCH [branch]
#include "../../shaders/SMAA.hlsl"

Texture2D g_t0 : register(t0);
Texture2D g_t1 : register(t1);
Texture2D g_t2 : register(t2);

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

// t0 = the image as stored (gamma) -> edges (rg).
float4 PS_SmaaEdges(VSOut i) : SV_Target
{
    float4 offset[3];
    SMAAEdgeDetectionVS(i.uv, offset);
    return float4(SMAALumaEdgeDetectionPS(i.uv, offset, g_t0), 0.0, 0.0);
}

// t0 = edges, t1 = area texture (RG8), t2 = search texture (R8).
float4 PS_SmaaWeights(VSOut i) : SV_Target
{
    float2 pixcoord;
    float4 offset[3];
    SMAABlendingWeightCalculationVS(i.uv, pixcoord, offset);
    return SMAABlendingWeightCalculationPS(i.uv, pixcoord, offset, g_t0, g_t1, g_t2, 0.0);
}

// t0 = the image (sRGB view where there is one), t1 = blending weights. The compare split's game
// side keeps the game's pixels.
float4 PS_SmaaBlend(VSOut i) : SV_Target
{
    float s = g_split.x;
    if ((s > 0.0 && i.uv.x < s) || (s < 0.0 && i.uv.x > -s)) return g_t0.SampleLevel(g_point, i.uv, 0);
    float4 offset;
    SMAANeighborhoodBlendingVS(i.uv, offset);
    return SMAANeighborhoodBlendingPS(i.uv, offset, g_t0, g_t1);
}
