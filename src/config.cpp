#include "config.h"
#include "inifile.h"
#include "keys.h"
#include "log.h"
#include <windows.h>
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <utility>

namespace tmshaders {

#define TMVS_FIELD(key, label, cat, kind, member, mn, mx) {key, label, cat, Field::kind, offsetof(Settings, member), mn, mx}

const std::vector<Field>& fields() {
    static const std::vector<Field> table = {
        TMVS_FIELD("ShadowStrength", "Sun shadows", "Lighting", Float, shadowStrength, 0.0f, 1.0f),
        TMVS_FIELD("LongShadows", "Long shadows", "Lighting", Float, longShadows, 0.0f, 1.0f),
        TMVS_FIELD("AOStrength", "Ambient occlusion", "Lighting", Float, aoStrength, 0.0f, 2.0f),
        TMVS_FIELD("NeonLight", "Neon light spill", "Lighting", Float, neonLight, 0.0f, 2.0f),
        TMVS_FIELD("CarHeadlights", "Car headlights", "Lighting", Float, carHeadlights, 0.0f, 1.0f),
        TMVS_FIELD("CarHeadlightRange", "Headlight range (m)", "Lighting", Float, carHeadlightRange, 20.0f, 200.0f),
        TMVS_FIELD("CarHeadlightBeam", "Headlight beam", "Lighting", Float, carHeadlightBeam, 0.0f, 1.0f),
        TMVS_FIELD("GlobalIllumination", "Bounce light", "Lighting", Float, globalIllumination, 0.0f, 2.0f),
        TMVS_FIELD("SunLight", "Sun tint", "Lighting", Float, sunLight, 0.0f, 1.5f),
        TMVS_FIELD("AmbientTint", "Ambient tint", "Lighting", Float, ambientTint, 0.0f, 1.5f),
        TMVS_FIELD("ShadowLength", "Shadow length (m)", "Lighting", Float, shadowLength, 1.0f, 30.0f),
        TMVS_FIELD("LongShadowRange", "Long shadow range (m)", "Lighting", Float, longShadowRange, 30.0f, 250.0f),
        TMVS_FIELD("LongShadowQuality", "Gap-free long shadows", "Lighting", Int, longShadowQuality, 0.0f, 1.0f),
        TMVS_FIELD("ShadowFilter", "Shadow filter", "Lighting", Int, shadowFilter, 0.0f, 1.0f),
        TMVS_FIELD("AORadius", "AO radius (m)", "Lighting", Float, aoRadius, 0.3f, 5.0f),
        TMVS_FIELD("SunColor", "Sun colour", "Lighting", Color, sunColor, 0.0f, 1.0f),
        TMVS_FIELD("GameSunColor", "Game sun colour", "Lighting", Float, gameSunColor, 0.0f, 1.0f),
        TMVS_FIELD("SkyColor", "Sky colour", "Lighting", Color, skyColor, 0.0f, 1.0f),
        TMVS_FIELD("SunElevation", "Sun height", "Lighting", Float, sunElevationOverride, -1.0f, 90.0f),
        TMVS_FIELD("SunAzimuth", "Sun direction", "Lighting", Float, sunAzimuthOverride, -1.0f, 360.0f),

        TMVS_FIELD("SkyMode", "Sky", "Sky", Int, skyMode, 0.0f, 5.0f),
        TMVS_FIELD("SkyEnhance", "Sky enhancement", "Sky", Float, skyEnhance, 0.0f, 1.0f),
        TMVS_FIELD("SkyBrightness", "Sky brightness", "Sky", Float, skyBrightness, 0.2f, 3.0f),
        TMVS_FIELD("SkyNight", "Night darkening", "Sky", Float, skyNight, -1.0f, 1.0f),
        TMVS_FIELD("NightDepth", "Night depth", "Sky", Float, nightDepth, 0.0f, 1.0f),
        TMVS_FIELD("SkyRotation", "Sky rotation", "Sky", Float, skyRotation, 0.0f, 360.0f),
        TMVS_FIELD("SunGlow", "Sun glow", "Sky", Float, sunGlow, 0.0f, 2.0f),
        TMVS_FIELD("CloudAmount", "Sky clouds", "Sky", Float, cloudAmount, 0.0f, 1.0f),
        TMVS_FIELD("StarAmount", "Stars", "Sky", Float, starAmount, 0.0f, 3.0f),
        TMVS_FIELD("AuroraSpeed", "Aurora movement", "Sky", Float, auroraSpeed, 0.0f, 4.0f),
        TMVS_FIELD("SkyEffectSize", "Black hole size", "Sky", Float, skyEffectSize, 0.0f, 6.0f),
        TMVS_FIELD("BlackHoleAzimuth", "Black hole direction", "Sky", Float, blackHoleAzimuth, 0.0f, 360.0f),
        TMVS_FIELD("BlackHoleElevation", "Black hole height", "Sky", Float, blackHoleElevation, -10.0f, 60.0f),
        TMVS_FIELD("PlanetType", "Planet", "Sky", Int, planetType, 0.0f, 3.0f),
        TMVS_FIELD("PlanetSize", "Planet size", "Sky", Float, planetSize, 0.0f, 2.5f),
        TMVS_FIELD("PlanetView", "Ring world view", "Sky", Int, planetView, 0.0f, 2.0f),
        TMVS_FIELD("PlanetAzimuth", "Planet direction", "Sky", Float, planetAzimuth, 0.0f, 360.0f),
        TMVS_FIELD("PlanetElevation", "Planet height", "Sky", Float, planetElevation, -10.0f, 60.0f),
        TMVS_FIELD("VolumetricClouds", "Volumetric clouds", "Sky", Float, volumetricClouds, 0.0f, 1.0f),
        TMVS_FIELD("CloudCoverage", "Cloud coverage", "Sky", Float, cloudCoverage, 0.05f, 1.0f),
        TMVS_FIELD("CloudHeight", "Cloud height (m)", "Sky", Float, cloudHeight, 300.0f, 4000.0f),

        TMVS_FIELD("FogDensity", "Haze density", "Haze and light shafts", Float, fogDensity, 0.0f, 6.0f),
        TMVS_FIELD("HazeDistance", "Haze distance", "Haze and light shafts", Float, hazeDistance, 0.1f, 1.0f),
        TMVS_FIELD("FogHeightFalloff", "Haze height falloff", "Haze and light shafts", Float, fogHeightFalloff, 0.0f, 3.0f),
        TMVS_FIELD("FogSunScatter", "Haze sun scattering", "Haze and light shafts", Float, fogSunScatter, 0.0f, 2.0f),
        TMVS_FIELD("GodRays", "Light shafts", "Haze and light shafts", Float, godRays, 0.0f, 2.0f),
        TMVS_FIELD("GodRayDecay", "Light shaft length", "Haze and light shafts", Float, godRayDecay, 0.9f, 0.995f),
        TMVS_FIELD("VolumetricLight", "Volumetric light", "Haze and light shafts", Float, volumetricLight, 0.0f, 2.0f),

        TMVS_FIELD("Bloom", "Bloom", "Bloom and lens", Float, bloom, 0.0f, 0.4f),
        TMVS_FIELD("BloomRadius", "Bloom radius", "Bloom and lens", Float, bloomRadius, 0.3f, 1.2f),
        TMVS_FIELD("HighlightBoost", "Light intensity", "Bloom and lens", Float, highlightBoost, 0.0f, 8.0f),
        TMVS_FIELD("BorderGlow", "Neon strip glow", "Bloom and lens", Float, borderGlow, 0.0f, 5.0f),
        TMVS_FIELD("Floodlights", "Floodlights", "Bloom and lens", Float, floodlights, 0.0f, 3.0f),
        TMVS_FIELD("LampGlare", "Lamp glare", "Bloom and lens", Float, lampGlare, 0.0f, 1.0f),
        TMVS_FIELD("LampHaze", "Lamp haze glow", "Bloom and lens", Float, lampHaze, 0.0f, 4.0f),
        TMVS_FIELD("LampSkyHalos", "Lamp halos over the sky", "Bloom and lens", Bool, lampSkyHalos, 0.0f, 1.0f),
        TMVS_FIELD("LensFlare", "Lens flare", "Bloom and lens", Float, lensFlare, 0.0f, 1.5f),
        TMVS_FIELD("ChromaticAberration", "Chromatic aberration", "Bloom and lens", Float, chromaticAberration, 0.0f, 1.0f),
        TMVS_FIELD("Vignette", "Vignette", "Bloom and lens", Float, vignette, 0.0f, 1.0f),
        TMVS_FIELD("FilmGrain", "Film grain", "Bloom and lens", Float, filmGrain, 0.0f, 0.15f),

        TMVS_FIELD("Exposure", "Exposure (EV)", "Colour", Float, exposure, -2.0f, 2.0f),
        TMVS_FIELD("Contrast", "Contrast", "Colour", Float, contrast, 0.7f, 1.5f),
        TMVS_FIELD("Saturation", "Saturation", "Colour", Float, saturation, 0.0f, 2.0f),
        TMVS_FIELD("Vibrance", "Vibrance", "Colour", Float, vibrance, -0.5f, 1.0f),
        TMVS_FIELD("Temperature", "Temperature", "Colour", Float, temperature, -1.0f, 1.0f),
        TMVS_FIELD("Tint", "Tint", "Colour", Float, tint, -1.0f, 1.0f),
        TMVS_FIELD("AutoExposure", "Auto exposure", "Colour", Float, autoExposure, 0.0f, 1.0f),
        TMVS_FIELD("Lift", "Lift", "Colour", Float, lift, -0.1f, 0.1f),
        TMVS_FIELD("Gamma", "Gamma", "Colour", Float, gamma, 0.6f, 1.6f),
        TMVS_FIELD("Gain", "Gain", "Colour", Float, gain, 0.6f, 1.6f),
        TMVS_FIELD("SplitToning", "Split toning", "Colour", Float, shadowTint, 0.0f, 1.0f),
        TMVS_FIELD("ToneKnee", "Highlight roll-off", "Colour", Float, toneKnee, 0.3f, 0.9f),
        TMVS_FIELD("NightSurfaces", "Floodlit surfaces", "Colour", Float, nightSurfaces, 0.4f, 1.0f),
        TMVS_FIELD("ToneCurve", "Tone curve", "Colour", Int, toneCurve, 0.0f, 2.0f),

        TMVS_FIELD("Rain", "Rain", "Weather and surfaces", Float, rain, 0.0f, 2.0f),
        TMVS_FIELD("Snow", "Snow", "Weather and surfaces", Float, snow, 0.0f, 2.0f),
        TMVS_FIELD("Wetness", "Wet roads", "Weather and surfaces", Float, wetness, 0.0f, 1.0f),
        TMVS_FIELD("Puddles", "Puddles", "Weather and surfaces", Float, puddles, 0.0f, 1.0f),
        TMVS_FIELD("SnowCover", "Snow on the ground", "Weather and surfaces", Float, snowCover, 0.0f, 1.0f),
        TMVS_FIELD("Lightning", "Lightning", "Weather and surfaces", Float, lightning, 0.0f, 1.0f),
        TMVS_FIELD("Wind", "Wind", "Weather and surfaces", Float, wind, 0.0f, 1.0f),
        TMVS_FIELD("LensDrops", "Lens drops", "Weather and surfaces", Bool, lensDrops, 0.0f, 1.0f),
        TMVS_FIELD("WeatherShelter", "Dry under roofs", "Weather and surfaces", Bool, weatherShelter, 0.0f, 1.0f),
        TMVS_FIELD("Spray", "Car spray", "Weather and surfaces", Float, spray, 0.0f, 1.0f),
        TMVS_FIELD("WeatherSound", "Weather volume", "Weather and surfaces", Float, weatherSound, 0.0f, 2.0f),
        TMVS_FIELD("Reflections", "Track reflections", "Weather and surfaces", Float, reflections, 0.0f, 2.0f),
        TMVS_FIELD("ReflectionBlur", "Reflection blur", "Weather and surfaces", Float, reflectionBlur, 0.0f, 1.0f),
        TMVS_FIELD("WaterSurfaces", "Water", "Weather and surfaces", Float, waterSurfaces, 0.0f, 1.0f),
        TMVS_FIELD("WaterClarity", "Water clarity", "Weather and surfaces", Float, waterClarity, 0.0f, 1.0f),
        TMVS_FIELD("WaterLook", "Water look", "Weather and surfaces", Int, waterLook, 0.0f, 3.0f),
        TMVS_FIELD("WaterCalm", "Water calm", "Weather and surfaces", Float, waterCalm, 0.0f, 1.0f),
        TMVS_FIELD("WaterSplash", "Water splash", "Weather and surfaces", Float, waterSplash, 0.0f, 1.0f),
        TMVS_FIELD("GrassDetail", "Grass detail", "Weather and surfaces", Float, grassDetail, 0.0f, 1.0f),
        TMVS_FIELD("MowingStripes", "Mowing stripes", "Weather and surfaces", Float, mowingStripes, 0.0f, 1.0f),

        TMVS_FIELD("NeonTrail", "Neon trail", "Neon trail", Float, neonTrail, 0.0f, 3.0f),
        TMVS_FIELD("TrailColor", "Trail colour", "Neon trail", Color, trailColor, 0.0f, 1.0f),
        TMVS_FIELD("TrailWidth", "Trail width (m)", "Neon trail", Float, trailWidth, 0.05f, 1.0f),
        TMVS_FIELD("TrailTyres", "Tyre lines", "Neon trail", Bool, trailTyres, 0.0f, 1.0f),
        TMVS_FIELD("TrailDuration", "Trail fade (s)", "Neon trail", Float, trailDuration, 0.0f, 120.0f),
        TMVS_FIELD("TrailKeepRuns", "Earlier runs kept", "Neon trail", Int, trailKeepRuns, 0.0f, 5.0f),

        TMVS_FIELD("MotionBlur", "Motion blur", "Cinematic", Float, motionBlur, 0.0f, 1.5f),
        TMVS_FIELD("DepthOfField", "Depth of field", "Cinematic", Float, depthOfField, 0.0f, 1.0f),
        TMVS_FIELD("FocusDistance", "Focus distance (m)", "Cinematic", Float, focusDistance, 0.0f, 200.0f),
        TMVS_FIELD("DofAutofocus", "Focus on", "Cinematic", Int, dofAutofocus, 0.0f, 1.0f),
        TMVS_FIELD("BokehSize", "Max blur (px)", "Cinematic", Float, bokehSize, 2.0f, 24.0f),
        TMVS_FIELD("CinematicOnlyInReplays", "Cinematic in replays only", "Cinematic", Bool, cinematicOnlyInReplays, 0.0f, 1.0f),
        TMVS_FIELD("VideoCodec", "Video format", "Cinematic", Int, videoCodec, 0.0f, 3.0f),
        TMVS_FIELD("VideoQuality", "Video quality", "Cinematic", Int, videoQuality, 0.0f, 100.0f),
        TMVS_FIELD("Video10Bit", "10-bit video", "Cinematic", Bool, video10Bit, 0.0f, 1.0f),
        TMVS_FIELD("VideoBitrate", "Video bitrate (Mbit/s)", "Cinematic", Float, videoBitrate, 0.0f, 200.0f),
        TMVS_FIELD("VideoEncoder", "Video encoder", "Cinematic", Int, videoEncoder, 0.0f, 1.0f),
        TMVS_FIELD("VideoFfmpegPreset", "ffmpeg preset", "Cinematic", Int, videoFfmpegPreset, 0.0f, 2.0f),
        TMVS_FIELD("VideoExportBest", "Best export quality", "Cinematic", Bool, videoExportBest, 0.0f, 1.0f),
        TMVS_FIELD("VideoOwnFrames", "Blend samples in HDR", "Cinematic", Bool, videoOwnFrames, 0.0f, 1.0f),
        TMVS_FIELD("VideoShutter", "Shutter angle", "Cinematic", Float, videoShutter, 45.0f, 360.0f),
        TMVS_FIELD("VideoLensDof", "Lens depth of field", "Cinematic", Bool, videoLensDof, 0.0f, 1.0f),
        TMVS_FIELD("VideoGrain", "Video grain", "Cinematic", Float, videoGrain, 0.0f, 1.0f),
        TMVS_FIELD("VideoAspect", "Video crop", "Cinematic", Int, videoAspect, 0.0f, 2.0f),
        TMVS_FIELD("VideoHdr", "HDR10 video", "Cinematic", Bool, videoHdr, 0.0f, 1.0f),
        TMVS_FIELD("VideoHdrPeak", "HDR peak (nits)", "Cinematic", Float, videoHdrPeak, 400.0f, 4000.0f),
        TMVS_FIELD("VideoHdrWhite", "HDR paper white (nits)", "Cinematic", Float, videoHdrWhite, 100.0f, 400.0f),
        TMVS_FIELD("VideoSoundRender", "Render sound", "Cinematic", Bool, videoSoundRender, 0.0f, 1.0f),

        TMVS_FIELD("AntiAliasing", "Anti-aliasing", "Image quality", Int, antiAliasing, 0.0f, 1.0f),
        TMVS_FIELD("MSAASamples", "Anti-aliasing quality", "Image quality", Int, msaaSamples, 2.0f, 8.0f),
        TMVS_FIELD("TextureFiltering", "Texture filtering", "Image quality", Int, anisotropy, 0.0f, 16.0f),
        TMVS_FIELD("RoadSheenFix", "Road sheen fix", "Image quality", Int, roadSheenFix, 0.0f, 1.0f),
        TMVS_FIELD("TAA", "Temporal AA", "Image quality", Bool, taa, 0.0f, 1.0f),
        TMVS_FIELD("TAAJitter", "TAA jitter", "Image quality", Bool, taaJitter, 0.0f, 1.0f),
        TMVS_FIELD("TAAOverlayFix", "TAA overlay fix", "Image quality", Bool, taaOverlayFix, 0.0f, 1.0f),
        TMVS_FIELD("TAANoFXAA", "TAA replaces FXAA", "Image quality", Bool, taaNoFxaa, 0.0f, 1.0f),
        TMVS_FIELD("TAASharpen", "TAA sharpening", "Image quality", Float, taaSharpen, 0.0f, 1.0f),
        TMVS_FIELD("TAARawSamples", "TAA raw samples", "Image quality", Bool, taaRawSamples, 0.0f, 1.0f),
        TMVS_FIELD("TAACrisp", "TAA crispness", "Image quality", Float, taaCrisp, 0.0f, 1.0f),
        TMVS_FIELD("FXAA", "Edge smoothing", "Image quality", Bool, fxaa, 0.0f, 1.0f),
        TMVS_FIELD("SMAA", "SMAA instead of FXAA", "Image quality", Bool, smaa, 0.0f, 1.0f),
        TMVS_FIELD("Sharpen", "Sharpening", "Image quality", Float, sharpen, 0.0f, 1.0f),
        TMVS_FIELD("Quality", "Effect quality", "Image quality", Int, quality, 0.0f, 2.0f),
        TMVS_FIELD("AutoQuality", "Auto quality", "Image quality", Bool, autoQuality, 0.0f, 1.0f),
        TMVS_FIELD("TargetFPS", "Target FPS", "Image quality", Float, targetFps, 30.0f, 240.0f),
        TMVS_FIELD("RenderScale", "Render scale (FSR)", "Image quality", Float, renderScale, 0.5f, 1.0f),
        TMVS_FIELD("FsrSharpness", "FSR sharpening", "Image quality", Float, fsrSharpness, 0.0f, 1.0f),

        TMVS_FIELD("GameNight", "Real night", "Game integration", Bool, gameNight, 0.0f, 1.0f),
        TMVS_FIELD("EngineMoon", "Game moonlight", "Game integration", Int, engineMoon, 0.0f, 2.0f),
        TMVS_FIELD("GameSkyClouds", "Game clouds", "Game integration", Bool, gameSkyClouds, 0.0f, 1.0f),
        TMVS_FIELD("GameHdr", "Game HDR", "Game integration", Bool, gameHdr, 0.0f, 1.0f),
        TMVS_FIELD("EngineLights", "Game light sources", "Game integration", Bool, engineLights, 0.0f, 1.0f),
        TMVS_FIELD("CleanHighlights", "Clean highlights", "Game integration", Bool, cleanHighlights, 0.0f, 1.0f),
        TMVS_FIELD("CasterShadows", "Long mesh shadows", "Game integration", Bool, casterShadows, 0.0f, 1.0f),
        TMVS_FIELD("CasterAlphaTest", "Fence shadows", "Game integration", Bool, casterAlphaTest, 0.0f, 1.0f),
        TMVS_FIELD("CleanWater", "Clean water", "Game integration", Bool, cleanWater, 0.0f, 1.0f),
        TMVS_FIELD("WaterFarReflections", "Far water reflections", "Game integration", Bool, waterFarReflections, 0.0f, 1.0f),
        TMVS_FIELD("SharpWaterMirror", "Sharp mirror", "Game integration", Bool, sharpWaterMirror, 0.0f, 1.0f),
        TMVS_FIELD("OverlapFix", "Overlapping blocks: last placed on top", "Game integration", Bool, overlapFix, 0.0f, 1.0f),
#ifndef TMVS_MANIAPLANET
        TMVS_FIELD("RealisticClouds", "Realistic clouds", "Game integration", Bool, realisticClouds, 0.0f, 1.0f),
        TMVS_FIELD("EvenBlockLight", "Even light on platforms", "Game integration", Bool, evenBlockLight, 0.0f, 1.0f),
#endif
        TMVS_FIELD("GhostTint", "Ghost colour", "Game integration", Bool, ghostTint, 0.0f, 1.0f),
        TMVS_FIELD("GhostColor", "Colour", "Game integration", Color, ghostColor, 0.0f, 1.0f),
        TMVS_FIELD("GhostVisibility", "Ghost visibility", "Game integration", Float, ghostVisibility, 0.0f, 1.0f),
        TMVS_FIELD("ReadableGameDepth", "Effects in replays", "Game integration", Bool, readableGameDepth, 0.0f, 1.0f),
        TMVS_FIELD("ShadeMenuBars", "Replay menu shading", "Game integration", Bool, shadeMenuBars, 0.0f, 1.0f),
        TMVS_FIELD("VrEffects", "Effects in VR", "Game integration", Bool, vrEffects, 0.0f, 1.0f),
        TMVS_FIELD("VrComfort", "Comfort", "Game integration", Bool, vrComfort, 0.0f, 1.0f),
        TMVS_FIELD("VrQuality", "Quality in VR", "Game integration", Int, vrQuality, 0.0f, 2.0f),
        TMVS_FIELD("VrTaa", "TAA in VR", "Game integration", Bool, vrTaa, 0.0f, 1.0f),
        TMVS_FIELD("VrLensDrops", "Rain on the windshield", "Game integration", Bool, vrLensDrops, 0.0f, 1.0f),
        TMVS_FIELD("VrLensDistance", "Drop distance", "Game integration", Float, vrLensDistance, 0.0f, 3.0f),
        TMVS_FIELD("DisableGameFX", "Turn off game FX", "Game integration", Bool, disableGameFx, 0.0f, 1.0f),
        TMVS_FIELD("ViewDistance", "View distance", "Game integration", Int, viewDistance, 0.0f, 4.0f),
        TMVS_FIELD("BlockDetail", "Block detail", "Game integration", Int, blockDetail, 0.0f, 4.0f),
        TMVS_FIELD("GrassReach", "Grass reach", "Game integration", Int, grassReach, 0.0f, 3.0f),
        TMVS_FIELD("DisableGameMSAA", "Turn off game MSAA", "Game integration", Bool, disableGameMSAA, 0.0f, 1.0f),
        TMVS_FIELD("GameMaterials", "Game materials", "Game integration", Bool, gameMaterials, 0.0f, 1.0f),
        TMVS_FIELD("LegacyMaterials", "Ground materials", "Game integration", Bool, legacyMaterials, 0.0f, 1.0f),
        TMVS_FIELD("LegacyGameShadows", "Game shadows", "Game integration", Bool, legacyGameShadows, 0.0f, 1.0f),
        TMVS_FIELD("LegacyHdrClamp", "Road highlight fix", "Game integration", Bool, legacyHdrClamp, 0.0f, 1.0f),
        TMVS_FIELD("LegacyWetDirtRoads", "Wet dirt roads", "Game integration", Bool, legacyWetDirtRoads, 0.0f, 1.0f),
        TMVS_FIELD("LegacyGloss", "Road gloss", "Game integration", Float, legacyGloss, 0.0f, 1.0f),
        TMVS_FIELD("GameGBuffer", "Game normals", "Game integration", Bool, gameGBuffer, 0.0f, 1.0f),
        TMVS_FIELD("GameLight", "Night on game light", "Game integration", Bool, gameLight, 0.0f, 1.0f),
    };
    return table;
}

#undef TMVS_FIELD

const char* intensityName(Intensity level) {
    switch (level) {
        case Intensity::Low: return "Low";
        case Intensity::Medium: return "Medium";
        case Intensity::High: return "High";
        case Intensity::Extreme: return "Extreme";
        default: return "?";
    }
}

// Horror per level, all in one place (picked from pictures of C12 and IslandA2 at night, 2026-12-22): darker and
// foggier from Low to Extreme, the lamps weaker but never off.
//  - The haze: at full FogDensity alone hardly thicker than before, so it comes closer (HazeDistance) and stands higher
//    (FogHeightFalloff). At night it has the sky's colour: under a nearly black sky it only made the distance darker,
//    a brighter sky (SkyBrightness) shows it as fog.
//  - Closer haze makes the headlights' beam in it brighter, a white wall ahead: the beam goes down with it. About as
//    strong at every level (it is multiplied by the haze), a third weaker than first picked after driving with it.
//  - The closer haze takes from the lamps too: Floodlights makes up for that.
// Extreme's values are here and not in applyPreset: a map's [TMVS:...] tag counts from applyPreset, a tag made earlier
// has to give the same look.
static void applyHorrorLevel(Settings& s, int level) {
    struct Level {
        float floodlights, borderGlow, lampHaze, fogDensity, hazeDistance, fogHeightFalloff, carHeadlights, headlightBeam, skyBrightness, exposure;
    };
    static const Level kLevels[4] = {
        {0.8f, 0.5f, 2.0f, 3.0f, 0.35f, 0.4f, 0.9f, 0.19f, 0.3f, -0.46f},
        {0.7f, 0.42f, 2.0f, 4.5f, 0.25f, 0.3f, 0.87f, 0.12f, 0.35f, -0.5f},
        {0.6f, 0.34f, 2.0f, 5.5f, 0.17f, 0.2f, 0.83f, 0.08f, 0.4f, -0.53f},
        {0.5f, 0.28f, 2.0f, 6.0f, 0.12f, 0.1f, 0.8f, 0.055f, 0.45f, -0.55f},
    };
    const Level& v = kLevels[level];
    s.floodlights = v.floodlights;
    s.borderGlow = v.borderGlow;
    s.lampHaze = v.lampHaze;
    s.fogDensity = v.fogDensity;
    s.hazeDistance = v.hazeDistance;
    s.fogHeightFalloff = v.fogHeightFalloff;
    s.carHeadlights = v.carHeadlights;
    s.carHeadlightBeam = v.headlightBeam;
    s.skyBrightness = v.skyBrightness;
    s.exposure = v.exposure;
}

void applyIntensity(Settings& s, Preset preset, Intensity level) {
    if (level < Intensity::Low || level >= Intensity::Count || preset < Preset::Vibrant || preset >= Preset::Custom) return;
    const int i = static_cast<int>(level);
    // Below Extreme a hand-set value per level; Extreme keeps the preset's own (as up to 1.7) unless a
    // line below says otherwise.
    auto at = [i](float& v, float low, float medium, float high) {
        if (i < 3) v = i == 0 ? low : (i == 1 ? medium : high);
    };
    const bool nightPreset = preset == Preset::Neon || preset == Preset::Horizon || preset == Preset::Aurora || preset == Preset::Night;

    if (level == Intensity::Extreme) {
        // The real night (my spec of 2026-11-23): the scene very dark, the sky dark with its stars, the
        // car's headlights on. Up to 1.7 these presets kept a lot of the game's bright night.
        if (nightPreset) {
            if (preset != Preset::Horizon) s.skyNight = -1.0f; // automatic, at full depth
            s.nightDepth = 1.0f;
            s.carHeadlights = 1.0f;
            s.carHeadlightRange = 90.0f;
            s.carHeadlightBeam = 0.5f;
            // The game's floodlights at half: a floodlit stadium (C12, capture 065) stayed bright under
            // any darkening, its lamps light most of the picture.
            if (preset != Preset::Horizon) s.floodlights = 0.5f;
        }
        if (preset == Preset::Neon) s.exposure = 0.2f;   // was +1.5 over a half-dark night: the night would be day again
        if (preset == Preset::Night) {
            s.exposure = -0.3f;
            s.skyBrightness = 0.6f;
            s.starAmount = 2.0f;
        }
        if (preset == Preset::Aurora) s.skyEffectSize = 1.3f; // a strong aurora (1 = as up to 1.7)
        if (preset == Preset::Horror) applyHorrorLevel(s, i);
        return;
    }

    // The space skies only at Extreme: the black hole (it lights the stadium) and Ring World become the
    // starry night; the planet goes (it shows in the starry night too).
    if (s.skyMode == 3 || s.skyMode == 5) s.skyMode = 2;
    s.planetSize = 0.0f;

    // 1. Every preset: its effects toward neutral, neutral + f * (value - neutral), f from k (Low 0.2,
    //    Medium 0.5, High 0.78), half the step for a preset's character. The presets set by hand below
    //    overwrite what they set.
    const float k = i == 0 ? 0.2f : (i == 1 ? 0.5f : 0.78f);
    auto scale = [k](float& v, float neutral, float weight) {
        const float f = 1.0f - weight * (1.0f - k);
        v = neutral + f * (v - neutral);
    };
    scale(s.sunLight, 0.0f, 0.7f);
    scale(s.ambientTint, 0.0f, 1.0f);
    scale(s.globalIllumination, 0.0f, 1.0f);
    scale(s.gameSunColor, 1.0f, 1.0f);
    scale(s.neonLight, 0.0f, 0.7f);
    scale(s.godRays, 0.0f, 1.0f);
    scale(s.volumetricLight, 0.0f, 1.0f);
    scale(s.fogSunScatter, 0.0f, 1.0f);
    scale(s.sunGlow, 0.0f, 0.7f);
    scale(s.bloom, 0.0f, 1.0f);
    scale(s.highlightBoost, 1.0f, 0.5f);
    scale(s.borderGlow, 1.0f, 1.0f);
    scale(s.reflections, 0.0f, 1.0f);
    // The water (its mirror, waves and clarity) too: it looked the same from Low to Extreme.
    scale(s.waterSurfaces, 0.0f, 1.0f);
    scale(s.waterClarity, 0.0f, 1.0f);
    scale(s.autoExposure, 0.0f, 1.0f);
    scale(s.lensFlare, 0.0f, 1.0f);
    scale(s.chromaticAberration, 0.0f, 1.0f);
    scale(s.vignette, 0.0f, 1.0f);
    scale(s.filmGrain, 0.0f, 1.0f);
    scale(s.contrast, 1.0f, 1.0f);
    scale(s.saturation, 1.0f, 1.0f);
    scale(s.vibrance, 0.0f, 1.0f);
    scale(s.lift, 0.0f, 1.0f);
    scale(s.fogDensity, 0.0f, 0.5f);
    scale(s.skyEnhance, 0.0f, 1.0f);
    scale(s.volumetricClouds, 0.0f, 0.5f);
    scale(s.temperature, 0.0f, 0.5f);
    scale(s.tint, 0.0f, 0.5f);
    scale(s.shadowTint, 0.0f, 0.5f);
    scale(s.starAmount, 1.0f, 0.5f);

    // 2. Night presets: the game's night is bright. Low darkens it a notch and keeps the neon, the
    //    reflections and a nicer sky; each level goes further toward a real night (Extreme above).
    if (nightPreset) {
        s.skyNight = -1.0f;
        at(s.nightDepth, 0.1f, 0.4f, 0.65f);
        at(s.floodlights, 1.0f, 1.0f, 0.8f);
        s.carHeadlights = 0.0f;
    }

    // 3. By hand, per preset (my contact sheets, preview-intensity/*_v3.png).
    switch (preset) {
        case Preset::Vibrant:
            // Low: the game with shadows, a touch of warm light and colour. Medium: light shafts and haze
            // come in. High: most of Vibrant. Extreme: Vibrant as it was.
            at(s.sunLight, 0.35f, 0.45f, 0.52f);
            at(s.ambientTint, 0.25f, 0.4f, 0.48f);
            at(s.globalIllumination, 0.25f, 0.38f, 0.45f);
            at(s.gameSunColor, 0.92f, 0.82f, 0.75f);
            at(s.godRays, 0.35f, 0.9f, 1.2f); // High was 1.4: a touch less (my test 2026-11-27)
            at(s.volumetricLight, 0.1f, 0.3f, 0.45f);
            at(s.volumetricClouds, 0.0f, 0.2f, 0.35f);
            at(s.fogSunScatter, 0.25f, 0.45f, 0.6f);
            at(s.sunGlow, 0.35f, 0.55f, 0.75f);
            at(s.bloom, 0.04f, 0.06f, 0.075f);
            at(s.highlightBoost, 2.0f, 2.6f, 3.0f);
            at(s.borderGlow, 1.0f, 1.0f, 1.0f);
            at(s.reflections, 0.12f, 0.28f, 0.45f);
            at(s.autoExposure, 0.15f, 0.3f, 0.4f);
            at(s.lensFlare, 0.0f, 0.1f, 0.18f);
            at(s.chromaticAberration, 0.0f, 0.02f, 0.035f);
            at(s.vignette, 0.06f, 0.14f, 0.2f);
            at(s.filmGrain, 0.0f, 0.006f, 0.009f);
            at(s.contrast, 1.03f, 1.045f, 1.055f);
            at(s.saturation, 1.04f, 1.06f, 1.07f);
            at(s.vibrance, 0.12f, 0.18f, 0.22f);
            at(s.temperature, 0.03f, 0.05f, 0.065f);
            at(s.shadowTint, 0.08f, 0.16f, 0.21f);
            at(s.skyEnhance, 0.25f, 0.42f, 0.52f);
            at(s.neonLight, 0.3f, 0.38f, 0.42f);
            at(s.longShadows, 0.6f, 0.7f, 0.8f);
            // Low stays close to the game: lighter AO and shadows (the first sheet's Low was darker and
            // flatter than the game).
            at(s.aoStrength, 0.8f, 0.9f, 0.95f);
            at(s.shadowStrength, 0.8f, 0.88f, 0.92f);
            break;
        case Preset::Realistic:
            // The game's own colours and sky, only the light is new. Low: shadows and contact shadows,
            // a little bounce light. Medium: a soft haze and faint shafts. High: most of it.
            at(s.sunLight, 0.3f, 0.4f, 0.48f);
            at(s.ambientTint, 0.2f, 0.3f, 0.38f);
            at(s.globalIllumination, 0.3f, 0.45f, 0.6f);
            at(s.aoStrength, 0.85f, 0.95f, 1.05f);
            at(s.shadowStrength, 0.8f, 0.9f, 0.97f);
            at(s.longShadows, 0.6f, 0.7f, 0.8f);
            at(s.volumetricLight, 0.0f, 0.15f, 0.28f);
#ifndef TMVS_MANIAPLANET // no realistic clouds there
            at(s.volumetricClouds, 0.0f, 0.2f, 0.35f);
#endif
            at(s.fogDensity, 0.05f, 0.1f, 0.15f);
            at(s.godRays, 0.0f, 0.5f, 0.85f); // High was 1.0: a touch less (my test 2026-11-27)
            at(s.sunGlow, 0.2f, 0.3f, 0.35f);
            at(s.highlightBoost, 1.8f, 2.0f, 2.25f);
            at(s.bloom, 0.03f, 0.04f, 0.045f);
            at(s.vignette, 0.0f, 0.05f, 0.09f);
            at(s.autoExposure, 0.15f, 0.3f, 0.4f);
            at(s.exposure, -0.08f, -0.14f, -0.19f);
            at(s.contrast, 1.02f, 1.04f, 1.05f);
            at(s.saturation, 0.98f, 0.96f, 0.94f);
            at(s.mowingStripes, 0.15f, 0.25f, 0.3f);
            break;
        case Preset::RainyDay:
            // The rain grows with the level: a light shower at Low, the full rain at Extreme.
            at(s.rain, 0.2f, 0.4f, 0.55f);
            at(s.wetness, 0.35f, 0.55f, 0.7f);
            at(s.puddles, 0.1f, 0.2f, 0.3f);
            at(s.reflections, 0.35f, 0.55f, 0.75f);
            at(s.fogDensity, 0.6f, 1.0f, 1.3f);
            at(s.cloudCoverage, 0.7f, 0.85f, 0.9f);
            at(s.spray, 0.05f, 0.1f, 0.12f);
            at(s.godRays, 0.5f, 0.9f, 1.2f);
            break;
        case Preset::Storm:
            at(s.rain, 0.6f, 1.0f, 1.4f);
            at(s.wetness, 0.6f, 0.8f, 0.9f);
            at(s.puddles, 0.2f, 0.35f, 0.45f);
            at(s.reflections, 0.6f, 0.9f, 1.2f);
            at(s.lightning, 0.2f, 0.45f, 0.7f);
#ifdef TMVS_MANIAPLANET
            // ManiaPlanet's Storm closes in more (5 at Extreme, applyPreset): the same steps toward it.
            at(s.fogDensity, 2.3f, 3.4f, 4.1f);
#else
            at(s.fogDensity, 1.0f, 1.5f, 1.8f);
#endif
            at(s.skyNight, 0.2f, 0.3f, 0.38f);
            at(s.spray, 0.15f, 0.25f, 0.35f);
            at(s.wind, 0.5f, 0.7f, 0.8f);
            break;
        case Preset::Snowstorm:
            at(s.snow, 0.5f, 1.0f, 1.5f);
            at(s.fogDensity, 0.8f, 2.0f, 4.0f);
            at(s.wind, 0.4f, 0.6f, 0.8f);
            at(s.spray, 0.2f, 0.4f, 0.6f);
            break;
        case Preset::Night:
            // Low: the game's night a notch darker, a nicer sky, the neon and the reflections kept.
            at(s.exposure, 0.3f, 0.2f, 0.1f);
            at(s.borderGlow, 1.5f, 1.5f, 1.4f);
            at(s.reflections, 0.5f, 0.5f, 0.5f);
            at(s.starAmount, 1.2f, 1.4f, 1.6f);
            at(s.bloom, 0.08f, 0.08f, 0.08f);
            at(s.godRays, 0.2f, 0.35f, 0.45f);
            at(s.vignette, 0.08f, 0.14f, 0.18f);
            break;
        case Preset::Neon:
            at(s.borderGlow, 1.6f, 2.0f, 2.5f);
            at(s.bloom, 0.12f, 0.2f, 0.3f);
            at(s.godRays, 0.4f, 0.9f, 1.4f);
            at(s.exposure, 0.6f, 0.7f, 0.8f);
            at(s.globalIllumination, 0.5f, 0.7f, 0.85f);
            at(s.fogDensity, 0.3f, 0.4f, 0.5f);
            at(s.reflections, 0.5f, 0.6f, 0.7f);
            at(s.starAmount, 1.6f, 2.2f, 2.6f);
            break;
        case Preset::Horizon:
            // Below Extreme a starry night (the black hole is Extreme's), Horizon's cold grade.
            at(s.borderGlow, 1.6f, 2.0f, 2.5f);
            at(s.godRays, 0.3f, 0.6f, 1.0f);
            at(s.fogDensity, 0.4f, 0.6f, 0.75f);
            at(s.vignette, 0.15f, 0.25f, 0.35f);
            at(s.contrast, 1.06f, 1.1f, 1.14f);
            at(s.bloom, 0.08f, 0.1f, 0.12f);
            at(s.shadowLength, 12.0f, 16.0f, 20.0f);
            at(s.starAmount, 1.6f, 2.2f, 2.6f);
            break;
        case Preset::Aurora:
            // The aurora's strength grows with the level (SkyEffectSize with the aurora sky).
            at(s.skyEffectSize, 0.35f, 0.6f, 0.85f);
            at(s.borderGlow, 1.4f, 2.0f, 2.5f);
            at(s.highlightBoost, 2.5f, 3.0f, 3.5f);
            at(s.ambientTint, 0.5f, 0.7f, 0.8f);
            at(s.saturation, 1.05f, 1.09f, 1.12f);
            at(s.vibrance, 0.12f, 0.2f, 0.25f);
            at(s.temperature, -0.08f, -0.13f, -0.17f);
            at(s.tint, -0.05f, -0.1f, -0.12f);
            at(s.shadowTint, 0.3f, 0.45f, 0.52f);
            at(s.vignette, 0.12f, 0.2f, 0.25f);
            break;
        case Preset::Horror:
            // Black night at every level: the headlights and a little lamp light in the fog.
            applyHorrorLevel(s, i);
            at(s.skyNight, 0.75f, 0.85f, 0.93f);
            at(s.vignette, 0.3f, 0.4f, 0.48f);
            break;
        case Preset::GoldenHour:
            at(s.fogDensity, 0.1f, 0.2f, 0.26f); // the formula left a haze at Low (Extreme 0.3 since 2.1.1)
            break;
        case Preset::Dreamy:
            at(s.fogDensity, 0.15f, 0.35f, 0.55f);
            at(s.bloom, 0.06f, 0.1f, 0.15f);
            at(s.lift, 0.0f, 0.01f, 0.02f);
            break;
        case Preset::ReplayCinema:
            at(s.fogDensity, 0.08f, 0.2f, 0.3f); // Extreme 0.4 since 2.1.1 (was 1.0)
            at(s.godRays, 0.3f, 0.55f, 0.75f);   // Extreme 0.9 (was 1.6)
            break;
        default:
            break; // Competition, Performance: the formula above
    }
}

void applyLegacyIntensity(Settings& s, Preset preset, Intensity level) {
    if (level < Intensity::Low || level >= Intensity::Count || preset < Preset::Vibrant || preset >= Preset::Custom) return;
    const int i = static_cast<int>(level);
    // ESWC, Sunrise and Original (2.0, my TMO Rally sheet v3): the light effects find little there (no
    // game G-buffer, no materials, no lamp light): light shafts, sun glow, bounce light, the shadows'
    // tint and AO changed the picture by under 1 in 255 on my captures 166 and 167. What does reach it
    // is the haze, the glow and the sun's light. So these move further from neutral, more with each level:
    // the step a preset makes on Forever, times 1.4 (Low) to 3 (Extreme). The colour grade (contrast,
    // saturation, vibrance, white balance) stays as on Forever: a higher level means more light and
    // effects, not louder colours (my ESWC test 2026-12-01: Vibrant Extreme far too colourful).
    const float m = i == 0 ? 1.4f : (i == 1 ? 2.0f : (i == 2 ? 2.6f : 3.0f));
    auto push = [m](float& v, float neutral, float lo, float hi) {
        v = std::clamp(neutral + m * (v - neutral), lo, hi);
    };
    // Not the vignette (2.1.1): pushed to its 0.55 at High and Extreme it darkened the ground along the screen's
    // bottom edge and in the corners, grey under the haze (my ESWC test 2026-12-07, captures 437, 438, 443). It is no light.
    push(s.bloom, 0.0f, 0.0f, 0.35f);
    push(s.volumetricLight, 0.0f, 0.0f, 2.0f);
    push(s.fogDensity, 0.0f, 0.0f, 8.0f);
    push(s.sunLight, 0.0f, 0.0f, 1.5f);
}

const char* presetName(Preset preset) {
    switch (preset) {
        case Preset::Vibrant: return "Vibrant";
        case Preset::Realistic: return "Realistic";
        case Preset::GoldenHour: return "Golden Hour";
        case Preset::Dreamy: return "Dreamy";
        case Preset::Neon: return "Neon";
        case Preset::Horizon: return "Horizon";
        case Preset::Aurora: return "Aurora";
        case Preset::Competition: return "Competition";
        case Preset::Performance: return "Performance";
        case Preset::RainyDay: return "Rainy";
        case Preset::ReplayCinema: return "Replay Cinema";
        case Preset::Storm: return "Storm";
        case Preset::Snowstorm: return "Snowstorm";
        case Preset::Horror: return "Horror";
        case Preset::Night: return "Night";
        case Preset::Custom: return "Custom";
        default: return "?";
    }
}

const char* moodName(Mood mood) {
    switch (mood) {
        case Mood::Day: return "Day";
        case Mood::Dusk: return "Sunrise / Sunset";
        case Mood::Night: return "Night";
        default: return "Unknown";
    }
}

Mood classifyMood(const float c[3]) {
    // Stadium moods: day ~white, sunset ~(1, .56, .22), night ~(.33, .30, .44).
    const float luma = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
    if (luma < 0.5f) return Mood::Night;
    if (c[2] < 0.5f * c[0]) return Mood::Dusk;
    return Mood::Day;
}

Mood moodOfDayTime(float t) {
    // CMotionManagerWeathers::JumpToTimeRemapped maps the four quarters onto its day
    // animation: up to 0.25 the night, then sunrise, 0.5 - 0.75 the day, then sunset. The
    // first part of the day still has a low, warm sun (Rally at 0.515), and 0.75 itself is
    // where the sunset starts (Stadium's sunset maps). Stadium's day maps sit at 0.53 under a
    // high, white sun (B13, my screens of 2026-10-17): day, as the light colour said.
    if (t <= 0.25f) return Mood::Night;
    if (t < 0.525f || t >= 0.72f) return Mood::Dusk;
    return Mood::Day;
}

Settings Config::lookForMood(Mood m) const {
    Settings look = settings;
    if (m_mapLook || preset == kCustomPreset || !autoMood || manualPick || m == Mood::Unknown) return look;
    const std::string& p = moodPreset[static_cast<int>(m)];
    if (!p.empty()) namedSettings(p, look);
    return look;
}

namespace {

const wchar_t* const kMoodKeys[] = {L"PresetDay", L"PresetDusk", L"PresetNight"};
// [ResourcePacks]: "<Environment>.Day" ... (the menu says sunset for Dusk).
const wchar_t* const kPackMoodKeys[] = {L"Day", L"Sunset", L"Night"};

std::wstring widen(const std::string& text) {
    if (text.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring out(n > 0 ? n - 1 : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, &out[0], n);
    return out;
}

std::string narrow(const std::wstring& text) {
    if (text.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string out(n > 0 ? n - 1 : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, &out[0], n, nullptr, nullptr);
    return out;
}

// At most `bytes` bytes, never half a character (half of one is no file name and no text).
std::string cutUtf8(const std::string& text, size_t bytes) {
    if (text.size() <= bytes) return text;
    size_t n = bytes;
    while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) n--;
    return text.substr(0, n);
}

// Older settings files stored presets by index.
std::string presetFromText(const std::wstring& text, const std::string& fallback) {
    if (text.empty()) return fallback;
    if (iswdigit(text[0])) {
        const int i = _wtoi(text.c_str());
        // Index 10 was "Custom" before more presets were added.
        if (i >= 10 || i >= static_cast<int>(Preset::Custom)) return presetName(Preset::Custom);
        return i >= 0 ? presetName(static_cast<Preset>(i)) : fallback;
    }
    if (!_wcsicmp(text.c_str(), L"Keep")) return {};
    // Renamed in 1.2.
    if (!_wcsicmp(text.c_str(), L"Neon Night")) return "Neon";
    if (!_wcsicmp(text.c_str(), L"Event Horizon")) return "Horizon";
    if (!_wcsicmp(text.c_str(), L"Thunderstorm")) return "Storm";
    if (!_wcsicmp(text.c_str(), L"Cinematic")) return "Realistic";
    if (!_wcsicmp(text.c_str(), L"Rainy Day")) return "Rainy"; // 1.3
    return narrow(text);
}

// Machine settings that belong to the installation, not to a look. The neon trail is yours
// too: it stays when you switch presets.
bool isSystemField(const Field& f) {
    return !strcmp(f.key, "NeonTrail") || !strncmp(f.key, "Trail", 5) || !strcmp(f.key, "DisableGameMSAA") || !strcmp(f.key, "ReadableGameDepth") || !strcmp(f.key, "AutoQuality") ||
           !strcmp(f.key, "DisableGameFX") || !strcmp(f.key, "GameMaterials") || !strcmp(f.key, "TargetFPS") || !strcmp(f.key, "WeatherSound") || !strcmp(f.key, "CinematicOnlyInReplays") ||
           !strncmp(f.key, "Video", 5) || !strcmp(f.key, "TAAJitter") || !strcmp(f.key, "AntiAliasing") || !strncmp(f.key, "MSAA", 4) || !strcmp(f.key, "TextureFiltering") || !strcmp(f.key, "RoadSheenFix") || !strcmp(f.key, "ViewDistance") || !strcmp(f.key, "BlockDetail") || !strcmp(f.key, "GrassReach") || (!strncmp(f.key, "TAA", 3) && strcmp(f.key, "TAA")) || !strcmp(f.key, "GameNight") || !strcmp(f.key, "EngineMoon") || !strcmp(f.key, "GameSkyClouds") ||
           !strcmp(f.key, "CleanHighlights") || !strcmp(f.key, "GameHdr") || !strcmp(f.key, "EngineLights") ||
           !strcmp(f.key, "CasterShadows") || !strcmp(f.key, "CasterAlphaTest") || !strcmp(f.key, "ShadowFilter") || !strcmp(f.key, "CleanWater") || !strcmp(f.key, "WaterFarReflections") || !strcmp(f.key, "SharpWaterMirror") || !strcmp(f.key, "OverlapFix") || !strcmp(f.key, "EvenBlockLight") || !strcmp(f.key, "RealisticClouds") || !strcmp(f.key, "GameGBuffer") ||
           !strcmp(f.key, "GameLight") || !strcmp(f.key, "ShadeMenuBars") || !strcmp(f.key, "RenderScale") ||
           !strcmp(f.key, "FsrSharpness") || !strncmp(f.key, "Legacy", 6) || !strncmp(f.key, "Vr", 2) || !strncmp(f.key, "Ghost", 5);
}

void readFields(Settings& settings, const wchar_t* ini, const wchar_t* section, bool includeSystem, bool onlyTrail = false) {
    char* base = reinterpret_cast<char*>(&settings);
    for (const Field& f : fields()) {
        if (!includeSystem && isSystemField(f)) continue;
        // The machine settings read with the field table (the others are read one by one below).
        if (onlyTrail && strcmp(f.key, "NeonTrail") != 0 && strncmp(f.key, "Trail", 5) != 0 && strncmp(f.key, "Ghost", 5) != 0) continue;
        wchar_t key[64], value[128];
        swprintf(key, 64, L"%hs", f.key);
        if (!GetPrivateProfileStringW(section, key, L"", value, 128, ini)) continue;
        if (f.kind == Field::Bool) {
            *reinterpret_cast<bool*>(base + f.offset) = _wtoi(value) != 0;
        } else if (f.kind == Field::Int) {
            *reinterpret_cast<int*>(base + f.offset) = _wtoi(value);
        } else if (f.kind == Field::Color) {
            // A hand-edited file: a value that isn't a number keeps the one before.
            float c[3] = {};
            if (swscanf(value, L"%f,%f,%f", &c[0], &c[1], &c[2]) == 3 && std::isfinite(c[0]) && std::isfinite(c[1]) && std::isfinite(c[2])) {
                memcpy(base + f.offset, c, sizeof(c));
            }
        } else {
            const float v = static_cast<float>(_wtof(value));
            if (std::isfinite(v)) *reinterpret_cast<float*>(base + f.offset) = v;
        }
    }
    // A file from before SMAA (FXAA, no SMAA) keeps its FXAA: SMAA is only the new default.
    wchar_t value[16];
    if (!onlyTrail && GetPrivateProfileStringW(section, L"FXAA", L"", value, 16, ini) && !GetPrivateProfileStringW(section, L"SMAA", L"", value, 16, ini))
        settings.smaa = false;
}

void writeFields(const Settings& settings, IniFile& ini, const wchar_t* section, bool includeSystem) {
    const char* base = reinterpret_cast<const char*>(&settings);
    for (const Field& f : fields()) {
        if (!includeSystem && isSystemField(f)) continue;
        wchar_t key[64], value[128];
        swprintf(key, 64, L"%hs", f.key);
        if (f.kind == Field::Bool) {
            swprintf(value, 128, L"%d", *reinterpret_cast<const bool*>(base + f.offset) ? 1 : 0);
        } else if (f.kind == Field::Int) {
            swprintf(value, 128, L"%d", *reinterpret_cast<const int*>(base + f.offset));
        } else if (f.kind == Field::Color) {
            const float* c = reinterpret_cast<const float*>(base + f.offset);
            swprintf(value, 128, L"%.3f,%.3f,%.3f", c[0], c[1], c[2]);
        } else {
            swprintf(value, 128, L"%.4f", *reinterpret_cast<const float*>(base + f.offset));
        }
        ini.set(section, key, value);
    }
}

// Preset names become file names: keep them simple.
std::string sanitizeName(const std::string& name) {
    std::string out;
    for (char ch : name) {
        if (strchr("\\/:*?\"<>|", ch) || static_cast<unsigned char>(ch) < 32) continue;
        out += ch;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    return cutUtf8(out, 40);
}

bool isBuiltIn(const std::string& name) {
    for (int i = 0; i <= static_cast<int>(Preset::Custom); i++) {
        if (!_stricmp(name.c_str(), presetName(static_cast<Preset>(i)))) return true;
    }
    return false;
}

// --- Map looks ----------------------------------------------------------------------
// Written packed (see compactTag below). Also read as text, for tags typed by hand:
// "[TMVS] Preset=Snowstorm Snow=1.5 SkyColor=0.7,0.8,0.9": a built-in preset (spaces in its
// name written as "_"), then the settings that differ from it, keys as in settings.ini.
constexpr const char* kTagStart = "[TMVS]";

bool sameValue(const Field& f, const Settings& a, const Settings& b) {
    const char* pa = reinterpret_cast<const char*>(&a) + f.offset;
    const char* pb = reinterpret_cast<const char*>(&b) + f.offset;
    switch (f.kind) {
        case Field::Bool: return *reinterpret_cast<const bool*>(pa) == *reinterpret_cast<const bool*>(pb);
        case Field::Int: return *reinterpret_cast<const int*>(pa) == *reinterpret_cast<const int*>(pb);
        case Field::Color:
            for (int i = 0; i < 3; i++) {
                if (fabsf(reinterpret_cast<const float*>(pa)[i] - reinterpret_cast<const float*>(pb)[i]) > 5e-4f) return false;
            }
            return true;
        default: return fabsf(*reinterpret_cast<const float*>(pa) - *reinterpret_cast<const float*>(pb)) <= 5e-4f;
    }
}

float clampTo(const Field& f, float v) {
    if (!std::isfinite(v)) return f.min; // "nan" and "inf" parse; they would pass both comparisons
    return v < f.min ? f.min : (v > f.max ? f.max : v);
}

// A value from a map: anything out of range is clamped, it is someone else's file.
void parseValue(const Field& f, const std::string& value, Settings& s) {
    char* p = reinterpret_cast<char*>(&s) + f.offset;
    switch (f.kind) {
        case Field::Bool: *reinterpret_cast<bool*>(p) = atoi(value.c_str()) != 0; break;
        case Field::Int: *reinterpret_cast<int*>(p) = static_cast<int>(clampTo(f, static_cast<float>(atoi(value.c_str())))); break;
        case Field::Color: {
            float c[3] = {};
            if (sscanf(value.c_str(), "%f,%f,%f", &c[0], &c[1], &c[2]) != 3) break;
            if (!std::isfinite(c[0]) || !std::isfinite(c[1]) || !std::isfinite(c[2])) break;
            for (int i = 0; i < 3; i++) reinterpret_cast<float*>(p)[i] = c[i] < 0.0f ? 0.0f : (c[i] > 1.0f ? 1.0f : c[i]);
            break;
        }
        default: {
            const float v = static_cast<float>(atof(value.c_str()));
            if (std::isfinite(v)) *reinterpret_cast<float*>(p) = clampTo(f, v);
            break;
        }
    }
}

int builtInIndex(const std::string& name) {
    for (int i = 0; i < static_cast<int>(Preset::Custom); i++) {
        if (!_stricmp(name.c_str(), presetName(static_cast<Preset>(i)))) return i;
    }
    if (!_stricmp(name.c_str(), "Rainy Day")) return static_cast<int>(Preset::RainyDay); // renamed in 1.3
    return -1;
}

// --- Compact map tags: "[TMVS:<base64url>]" ---------------------------------------------
// The editor's comment box is short, so the look is packed: version, base preset, then per
// differing setting its number and its value in one byte (colours three). Both tables are
// append-only: a number, once given, always means the same setting or preset.
const char* const kTagKeys[] = {
    "AOStrength", "AORadius", "ShadowStrength", "ShadowLength", "LongShadows", "LongShadowRange", "NeonLight",
    "GlobalIllumination", "SunLight", "AmbientTint", "SunColor", "GameSunColor", "SkyColor", "SunElevation", "SunAzimuth",
    "SkyMode", "SkyNight", "NightDepth", "SkyRotation", "SkyBrightness", "CloudAmount", "StarAmount", "SkyEffectSize", "PlanetSize",
    "PlanetType", "PlanetView", "PlanetAzimuth", "PlanetElevation", "VolumetricClouds", "CloudCoverage", "CloudHeight",
    "SkyEnhance", "SunGlow", "FogDensity", "FogHeightFalloff", "FogSunScatter", "GodRays", "VolumetricLight", "GodRayDecay",
    "Bloom", "BloomRadius", "HighlightBoost", "LensFlare", "ChromaticAberration", "Vignette", "FilmGrain", "Exposure",
    "AutoExposure", "Contrast", "Saturation", "Vibrance", "Temperature", "Tint", "Lift", "Gamma", "Gain", "SplitToning",
    "Wetness", "Rain", "Snow", "SnowCover", "Puddles", "Lightning", "LensDrops", "WaterSurfaces", "Reflections",
    "GrassDetail", "MowingStripes", "Wind", "Spray", "MotionBlur", "DepthOfField", "FocusDistance", "BokehSize", "FXAA",
    "TAA", "Sharpen", "Quality", "BlackHoleAzimuth", "BlackHoleElevation", "AuroraSpeed", "ReflectionBlur",
    "WeatherShelter", "HazeDistance", "BorderGlow", "DofAutofocus", "LampGlare", "LampHaze", "LampSkyHalos", "Floodlights",
    "SMAA", "WaterSplash", "WaterClarity", "CarHeadlights",
    "CarHeadlightRange", "CarHeadlightBeam",
};
const char* const kTagPresets[] = {
    "Vibrant", "Realistic", "Golden Hour", "Dreamy", "Neon", "Horizon", "Aurora", "Competition", "Performance",
    "Rainy", "Replay Cinema", "Storm", "Snowstorm", "Horror", "Night",
};
constexpr unsigned char kTagVersion = 1;
const char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

const Field* fieldByKey(const char* key) {
    for (const Field& f : fields()) {
        if (!_stricmp(f.key, key)) return &f;
    }
    return nullptr;
}

unsigned char quantize(float v, float lo, float hi) {
    const float t = hi > lo ? (v - lo) / (hi - lo) : 0.0f;
    return static_cast<unsigned char>(lroundf((t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t)) * 255.0f));
}

float dequantize(unsigned char q, float lo, float hi) {
    return lo + (hi - lo) * (q / 255.0f);
}

std::string encodeBase64(const std::vector<unsigned char>& bytes) {
    std::string out;
    for (size_t i = 0; i < bytes.size(); i += 3) {
        const unsigned v = (bytes[i] << 16) | ((i + 1 < bytes.size() ? bytes[i + 1] : 0) << 8) | (i + 2 < bytes.size() ? bytes[i + 2] : 0);
        const size_t chars = i + 2 < bytes.size() ? 4 : (i + 1 < bytes.size() ? 3 : 2);
        for (size_t k = 0; k < chars; k++) out += kBase64[(v >> (18 - 6 * k)) & 63];
    }
    return out;
}

bool decodeBase64(const std::string& text, std::vector<unsigned char>& bytes) {
    unsigned v = 0;
    int bits = 0;
    for (char ch : text) {
        const char* at = strchr(kBase64, ch);
        if (!at || !ch) return false;
        v = (v << 6) | static_cast<unsigned>(at - kBase64);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            bytes.push_back(static_cast<unsigned char>((v >> bits) & 0xff));
        }
    }
    return true;
}

std::string compactTag(int presetIndex, const Settings& base, const Settings& s) {
    std::vector<unsigned char> bytes = {kTagVersion, static_cast<unsigned char>(presetIndex)};
    for (int k = 0; k < static_cast<int>(sizeof(kTagKeys) / sizeof(kTagKeys[0])); k++) {
        const Field* f = fieldByKey(kTagKeys[k]);
        if (!f || isSystemField(*f) || sameValue(*f, base, s)) continue;
        const char* p = reinterpret_cast<const char*>(&s) + f->offset;
        bytes.push_back(static_cast<unsigned char>(k));
        switch (f->kind) {
            case Field::Bool: bytes.push_back(*reinterpret_cast<const bool*>(p) ? 1 : 0); break;
            case Field::Int: bytes.push_back(static_cast<unsigned char>(*reinterpret_cast<const int*>(p) - static_cast<int>(f->min))); break;
            case Field::Color:
                for (int i = 0; i < 3; i++) bytes.push_back(quantize(reinterpret_cast<const float*>(p)[i], 0.0f, 1.0f));
                break;
            default: bytes.push_back(quantize(*reinterpret_cast<const float*>(p), f->min, f->max)); break;
        }
    }
    return "[TMVS:" + encodeBase64(bytes) + "]";
}

// False when the text is no valid compact tag (a newer version is skipped, not guessed).
bool lookFromCompact(const std::string& text, Settings& look, std::string& base) {
    std::vector<unsigned char> b;
    if (!decodeBase64(text, b) || b.size() < 2 || b[0] != kTagVersion) return false;
    const size_t presets = sizeof(kTagPresets) / sizeof(kTagPresets[0]);
    base = b[1] < presets ? kTagPresets[b[1]] : "Vibrant";
    applyPreset(look, static_cast<Preset>(builtInIndex(base) < 0 ? 0 : builtInIndex(base)));
    for (size_t i = 2; i < b.size();) {
        const size_t k = b[i++];
        if (k >= sizeof(kTagKeys) / sizeof(kTagKeys[0])) return true; // a newer setting: the rest can't be read
        const Field* f = fieldByKey(kTagKeys[k]);
        if (!f) return true;
        char* p = reinterpret_cast<char*>(&look) + f->offset;
        const size_t need = f->kind == Field::Color ? 3 : 1;
        if (i + need > b.size()) return true;
        if (!isSystemField(*f)) {
            switch (f->kind) {
                case Field::Bool: *reinterpret_cast<bool*>(p) = b[i] != 0; break;
                case Field::Int: *reinterpret_cast<int*>(p) = static_cast<int>(clampTo(*f, f->min + b[i])); break;
                case Field::Color:
                    for (int c = 0; c < 3; c++) reinterpret_cast<float*>(p)[c] = dequantize(b[i + c], 0.0f, 1.0f);
                    break;
                default: *reinterpret_cast<float*>(p) = dequantize(b[i], f->min, f->max); break;
            }
        }
        i += need;
    }
    return true;
}

// The look in a map's comments, on top of `look` (which brings your machine settings).
// False when there is no tag.
bool lookFromComments(const std::string& comments, Settings& look, std::string& base) {
    // The tag may sit anywhere in the comments, in any case.
    std::string lower = comments;
    for (char& ch : lower) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
    const size_t compact = lower.find("[tmvs:");
    if (compact != std::string::npos) {
        const size_t end = comments.find(']', compact);
        // Pasting (or a web page showing the comments) may break the code over lines.
        std::string code;
        for (size_t i = compact + 6; end != std::string::npos && i < end; i++) {
            if (!isspace(static_cast<unsigned char>(comments[i]))) code += comments[i];
        }
        if (end != std::string::npos && lookFromCompact(code, look, base)) return true;
        TMVS_LOG("config: the map's code \"%s\" can't be read%s", comments.substr(compact, end == std::string::npos ? 60 : end - compact + 1).c_str(),
                 end == std::string::npos ? " (no closing ], cut off?)" : "");
    }
    const size_t at = lower.find("[tmvs]");
    if (at == std::string::npos) return false;
    size_t end = comments.find_first_of("\r\n", at);
    const std::string line = comments.substr(at + strlen(kTagStart), end == std::string::npos ? std::string::npos : end - at - strlen(kTagStart));

    std::vector<std::pair<std::string, std::string>> pairs;
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && (isspace(static_cast<unsigned char>(line[i])) || line[i] == ';')) i++;
        const size_t start = i;
        while (i < line.size() && !isspace(static_cast<unsigned char>(line[i])) && line[i] != ';') i++;
        const std::string token = line.substr(start, i - start);
        const size_t eq = token.find('=');
        if (eq != std::string::npos && eq > 0) pairs.emplace_back(token.substr(0, eq), token.substr(eq + 1));
    }
    base = "Vibrant";
    for (const auto& kv : pairs) {
        if (_stricmp(kv.first.c_str(), "Preset") != 0) continue;
        std::string name = kv.second;
        for (char& ch : name) {
            if (ch == '_') ch = ' ';
        }
        const int index = builtInIndex(name);
        if (index >= 0) base = presetName(static_cast<Preset>(index));
    }
    applyPreset(look, static_cast<Preset>(builtInIndex(base)));
    for (const auto& kv : pairs) {
        for (const Field& f : fields()) {
            if (!_stricmp(kv.first.c_str(), f.key) && !isSystemField(f)) parseValue(f, kv.second, look);
        }
    }
    return true;
}

} // namespace

// --- Share codes: "TMVS1:<base64url>" --------------------------------------------------------
// A look as one line of text for Discord and the like. The text inside is "V=1;Key=Value;..." with
// every setting of a preset (the machine settings are not part of one) that differs from the
// Settings defaults. The defaults, not a preset, are the base: presets are tuned per game and per
// version, so a code based on one would look different on the other side. A change of a Settings
// default must therefore bump the version (TMVS2) and keep reading TMVS1 against the old default,
// or keep the old value in shareCodeBase (as Sharpen does): tools/keystest.cpp carries a golden
// code that fails when that happens by accident.
namespace {

constexpr size_t kShareMaxBody = 12000;      // characters of base64 we read (a full code is ~3000)
constexpr size_t kShareMaxText = 1u << 20;   // anything longer is not a share code, don't even scan it

// The shortest text that reads back as exactly this float.
std::string shortestFloat(float v) {
    char text[40];
    for (int digits = 1; digits <= 9; digits++) {
        snprintf(text, sizeof(text), "%.*g", digits, static_cast<double>(v));
        if (strtof(text, nullptr) == v) break;
    }
    return text;
}

bool sameExactly(const Field& f, const Settings& a, const Settings& b) {
    const size_t size = f.kind == Field::Bool ? sizeof(bool) : (f.kind == Field::Color ? sizeof(float) * 3 : sizeof(float));
    return memcmp(reinterpret_cast<const char*>(&a) + f.offset, reinterpret_cast<const char*>(&b) + f.offset, size) == 0;
}

bool finiteFloats(const Field& f, const Settings& s) {
    if (f.kind == Field::Bool || f.kind == Field::Int) return true;
    const float* p = reinterpret_cast<const float*>(reinterpret_cast<const char*>(&s) + f.offset);
    for (int i = 0; i < (f.kind == Field::Color ? 3 : 1); i++) {
        if (!std::isfinite(p[i])) return false;
    }
    return true;
}

// The whole of `text` as a finite number.
bool wholeFloat(const std::string& text, float& out) {
    if (text.empty() || text.size() > 24) return false;
    char* end = nullptr;
    const double v = strtod(text.c_str(), &end);
    if (end != text.c_str() + text.size() || !std::isfinite(v) || fabs(v) > 1e9) return false;
    out = static_cast<float>(v);
    return true;
}

// A value from a share code into `s`: false = not a valid value for this setting (nothing is
// written). Out of range is clamped (someone else's text), `clamped` says so.
bool shareValue(const Field& f, const std::string& value, Settings& s, bool& clamped) {
    char* p = reinterpret_cast<char*>(&s) + f.offset;
    clamped = false;
    switch (f.kind) {
        case Field::Bool:
            if (value != "0" && value != "1") return false;
            *reinterpret_cast<bool*>(p) = value == "1";
            return true;
        case Field::Int: {
            float v;
            if (!wholeFloat(value, v) || v != floorf(v)) return false;
            const float c = clampTo(f, v);
            clamped = c != v;
            *reinterpret_cast<int*>(p) = static_cast<int>(c);
            return true;
        }
        case Field::Color: {
            float c[3];
            size_t from = 0;
            for (int i = 0; i < 3; i++) {
                const size_t comma = value.find(',', from);
                if ((i < 2) != (comma != std::string::npos)) return false;
                if (!wholeFloat(value.substr(from, comma == std::string::npos ? std::string::npos : comma - from), c[i])) return false;
                from = comma + 1;
            }
            for (int i = 0; i < 3; i++) {
                const float v = c[i] < f.min ? f.min : (c[i] > f.max ? f.max : c[i]);
                clamped |= v != c[i];
                reinterpret_cast<float*>(p)[i] = v;
            }
            return true;
        }
        default: {
            float v;
            if (!wholeFloat(value, v)) return false;
            const float c = clampTo(f, v);
            clamped = c != v;
            *reinterpret_cast<float*>(p) = c;
            return true;
        }
    }
}

// The base for the look's fields: what a share code does not mention.
void resetLookFields(Settings& s) {
    const Settings defaults = shareCodeBase();
    for (const Field& f : fields()) {
        if (isSystemField(f)) continue;
        const size_t size = f.kind == Field::Bool ? sizeof(bool) : (f.kind == Field::Color ? sizeof(float) * 3 : sizeof(float));
        memcpy(reinterpret_cast<char*>(&s) + f.offset, reinterpret_cast<const char*>(&defaults) + f.offset, size);
    }
}

} // namespace

Settings shareCodeBase() {
    Settings s;
    s.sharpen = 0.35f; // the default until 1.4
    s.taa = true;      // the default until 2.0 (off since: it smears moving things); old codes keep their meaning
    return s;
}

std::string shareCodeFor(const Settings& s) {
    const Settings defaults = shareCodeBase();
    std::string text = "V=1";
    for (const Field& f : fields()) {
        if (isSystemField(f) || sameExactly(f, s, defaults) || !finiteFloats(f, s)) continue;
        const char* p = reinterpret_cast<const char*>(&s) + f.offset;
        text += ';';
        text += f.key;
        text += '=';
        switch (f.kind) {
            case Field::Bool: text += *reinterpret_cast<const bool*>(p) ? "1" : "0"; break;
            case Field::Int: text += std::to_string(*reinterpret_cast<const int*>(p)); break;
            case Field::Color:
                for (int i = 0; i < 3; i++) text += (i ? "," : "") + shortestFloat(reinterpret_cast<const float*>(p)[i]);
                break;
            default: text += shortestFloat(*reinterpret_cast<const float*>(p)); break;
        }
    }
    return "TMVS1:" + encodeBase64(std::vector<unsigned char>(text.begin(), text.end()));
}

bool decodeShareCode(const std::string& text, Settings& look, ShareStats& stats, std::string& error) {
    stats = ShareStats();
    error.clear();
    if (text.empty()) {
        error = "The clipboard is empty.";
        return false;
    }
    if (text.size() > kShareMaxText) {
        error = "The clipboard text is far too long for a share code.";
        return false;
    }
    // "TMVS<version>:" anywhere in the text (a chat message around the code is fine). A map's
    // "[TMVS:" has no version and is another thing.
    std::string lower = text;
    for (char& ch : lower) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
    size_t body = std::string::npos;
    int version = 0;
    for (size_t at = lower.find("tmvs"); at != std::string::npos; at = lower.find("tmvs", at + 1)) {
        size_t i = at + 4;
        int v = 0;
        int digits = 0;
        for (; i < lower.size() && isdigit(static_cast<unsigned char>(lower[i])) && digits < 4; i++, digits++) v = v * 10 + (lower[i] - '0');
        if (digits && i < lower.size() && lower[i] == ':') {
            version = v;
            body = i + 1;
            break;
        }
    }
    if (body == std::string::npos) {
        error = "That is not a share code (it starts with TMVS1:).";
        return false;
    }
    if (version != 1) {
        error = "This code is from another version of the mod (TMVS" + std::to_string(version) + ", this one reads TMVS1).";
        return false;
    }
    // The code: base64 letters, a chat may have broken it over lines; a space, quote or
    // backtick ends it.
    std::string code;
    for (size_t i = body; i < text.size() && code.size() <= kShareMaxBody; i++) {
        const char ch = text[i];
        if (ch == '\r' || ch == '\n') continue;
        if (!ch || !strchr(kBase64, ch)) break;
        code += ch;
    }
    if (code.empty()) {
        error = "The code is empty.";
        return false;
    }
    if (code.size() > kShareMaxBody) {
        error = "The code is too long to be a share code.";
        return false;
    }
    std::vector<unsigned char> bytes;
    if (!decodeBase64(code, bytes) || bytes.empty()) {
        error = "The code is damaged (not valid Base64). Copy it again, all of it.";
        return false;
    }
    std::string data;
    for (unsigned char b : bytes) {
        if (b < 0x20 || b > 0x7e) {
            error = "The code is damaged (unreadable content). Copy it again, all of it.";
            return false;
        }
        data += static_cast<char>(b);
    }

    Settings work = look;
    resetLookFields(work);
    const std::vector<Field>& table = fields();
    std::vector<bool> seen(table.size(), false);
    bool marker = false;
    for (size_t i = 0; i <= data.size();) {
        size_t end = data.find(';', i);
        if (end == std::string::npos) end = data.size();
        const std::string token = data.substr(i, end - i);
        i = end + 1;
        if (token.empty()) continue;
        const size_t eq = token.find('=');
        const std::string key = token.substr(0, eq == std::string::npos ? token.size() : eq);
        const std::string value = eq == std::string::npos ? std::string() : token.substr(eq + 1);
        if (eq == std::string::npos || key.empty()) {
            stats.unknown++;
            continue;
        }
        if (!_stricmp(key.c_str(), "V")) {
            marker = true; // the format marker the encoder writes first
            continue;
        }
        const Field* f = fieldByKey(key.c_str());
        // Machine settings are never taken from a code, whoever wrote it.
        if (!f || isSystemField(*f)) {
            stats.unknown++;
            continue;
        }
        bool clamped = false;
        if (!shareValue(*f, value, work, clamped)) {
            stats.invalid++;
            continue;
        }
        const size_t index = static_cast<size_t>(f - table.data());
        if (!seen[index]) {
            seen[index] = true;
            stats.applied++;
        }
        if (clamped) stats.clamped++;
    }
    if (!marker && stats.applied == 0) {
        error = "No setting I know in that code (" + std::to_string(stats.unknown + stats.invalid) + " unreadable). Copy it again, all of it.";
        return false;
    }
    look = work;
    return true;
}

std::string shareStatusLine(const ShareStats& stats) {
    std::string line = "Loaded " + std::to_string(stats.applied) + " settings";
    if (stats.unknown) line += ", " + std::to_string(stats.unknown) + " unknown ignored";
    if (stats.invalid) line += ", " + std::to_string(stats.invalid) + " unreadable ignored";
    if (stats.clamped) line += ", " + std::to_string(stats.clamped) + " out of range";
    return line;
}

bool copyTextToClipboard(const std::string& ascii) {
    const std::wstring wide = widen(ascii);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (wide.size() + 1) * sizeof(wchar_t));
    if (!mem) return false;
    wchar_t* dst = static_cast<wchar_t*>(GlobalLock(mem));
    if (!dst) {
        GlobalFree(mem);
        return false;
    }
    memcpy(dst, wide.c_str(), (wide.size() + 1) * sizeof(wchar_t));
    GlobalUnlock(mem);
    // Another program may hold the clipboard for a moment.
    HWND owner = GetActiveWindow();
    if (!owner) owner = GetForegroundWindow();
    bool opened = false;
    for (int tries = 0; tries < 10 && !opened; tries++) {
        opened = OpenClipboard(owner) != 0;
        if (!opened) Sleep(10);
    }
    if (!opened) {
        GlobalFree(mem);
        return false;
    }
    EmptyClipboard();
    const bool ok = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
    if (!ok) GlobalFree(mem); // the clipboard owns the memory only after a successful SetClipboardData
    CloseClipboard();
    return ok;
}

bool textFromClipboard(std::string& text, std::string& error) {
    text.clear();
    error.clear();
    HWND owner = GetActiveWindow();
    if (!owner) owner = GetForegroundWindow();
    bool opened = false;
    for (int tries = 0; tries < 10 && !opened; tries++) {
        opened = OpenClipboard(owner) != 0;
        if (!opened) Sleep(10);
    }
    if (!opened) {
        error = "The clipboard is busy. Try again.";
        return false;
    }
    bool ok = false;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) {
        error = "The clipboard holds no text.";
    } else if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
        const size_t capacity = GlobalSize(data) / sizeof(wchar_t);
        const wchar_t* src = static_cast<const wchar_t*>(GlobalLock(data));
        if (src) {
            if (capacity > kShareMaxText) {
                error = "The clipboard text is far too long for a share code.";
            } else {
                size_t length = 0;
                while (length < capacity && src[length]) length++;
                text = narrow(std::wstring(src, length));
                ok = true;
            }
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    if (!ok && error.empty()) error = "The clipboard text can't be read.";
    return ok;
}

std::string Config::shareCode() const {
    return shareCodeFor(ownSettings());
}

bool Config::applyShareCode(const std::string& text, std::string& message) {
    Settings look = settings; // brings your machine settings
    ShareStats stats;
    if (!decodeShareCode(text, look, stats, message)) return false;
    // The built-in preset it is closest to is what "Unsaved changes to ..." and the reset arrows
    // refer to (as with a map's code). An exact copy of one simply is that preset. Compared at your
    // Intensity: a code of a preset at another level stays exactly the code's look (Custom).
    int best = 0;
    size_t fewest = SIZE_MAX;
    for (int i = 0; i < static_cast<int>(Preset::Custom); i++) {
        Settings base = look;
        applyPreset(base, static_cast<Preset>(i));
        applyIntensity(base, static_cast<Preset>(i), intensity);
        size_t differing = 0;
        for (const Field& f : fields()) {
            if (!isSystemField(f) && !sameExactly(f, base, look)) differing++;
        }
        if (differing < fewest) {
            fewest = differing;
            best = i;
        }
    }
    const std::string base = presetName(static_cast<Preset>(best));
    if (fewest == 0) {
        selectPreset(base);
    } else {
        Settings baseline = look;
        applyPreset(baseline, static_cast<Preset>(best));
        applyIntensity(baseline, static_cast<Preset>(best), intensity);
        look.enabled = settings.enabled;
        look.debugView = settings.debugView;
        settings = look;
        m_baseline = baseline;
        m_basePreset = base;
        preset = kCustomPreset; // yours, unsaved: "Save as preset" keeps it, no built-in or saved preset is touched
        m_mapLook = false;
        markDirty();
    }
    message = shareStatusLine(stats);
    TMVS_LOG("config: share code loaded (%s), closest preset %s", message.c_str(), base.c_str());
    return true;
}

std::vector<std::string> Config::presetNames() const {
    std::vector<std::string> names;
    for (int i = 0; i < static_cast<int>(Preset::Custom); i++) {
        names.push_back(presetName(static_cast<Preset>(i)));
    }
    names.insert(names.end(), m_userPresets.begin(), m_userPresets.end());
    return names;
}

bool Config::isUserPreset(const std::string& name) const {
    for (const auto& user : m_userPresets) {
        if (user == name) return true;
    }
    return false;
}

std::wstring Config::presetFile(const std::string& name) const {
    return m_presetDir + L"\\" + widen(name) + L".ini";
}

void Config::scanUserPresets() {
    m_userPresets.clear();
    WIN32_FIND_DATAW found{};
    HANDLE find = FindFirstFileW((m_presetDir + L"\\*.ini").c_str(), &found);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring file = found.cFileName;
        std::string name = narrow(file.substr(0, file.size() - 4));
        if (!name.empty() && !isBuiltIn(name)) m_userPresets.push_back(name);
    } while (FindNextFileW(find, &found));
    FindClose(find);
}

// A preset's values (built-in or your own); the machine settings stay those of `out`.
int Config::builtInLook() const {
    if (m_mapLook && previewPreset.empty()) return -1;
    const std::string& name = previewPreset.empty() ? preset : previewPreset;
    for (int i = 0; i < static_cast<int>(Preset::Custom); i++) {
        if (name == presetName(static_cast<Preset>(i))) return i;
    }
    return -1;
}

bool Config::namedSettings(const std::string& name, Settings& out) const {
    for (int i = 0; i < static_cast<int>(Preset::Custom); i++) {
        if (name == presetName(static_cast<Preset>(i))) {
            applyPreset(out, static_cast<Preset>(i));
            applyIntensity(out, static_cast<Preset>(i), intensity); // built-in presets only: yours stay as you saved them
            return true;
        }
    }
    if (!isUserPreset(name)) return false;
    applyPreset(out, Preset::Vibrant); // anything the file doesn't set
    readFields(out, presetFile(name).c_str(), L"Preset", false);
    return true;
}

unsigned long long Config::presetWritten(const std::string& name) const {
    WIN32_FILE_ATTRIBUTE_DATA data = {};
    if (!isUserPreset(name) || !GetFileAttributesExW(presetFile(name).c_str(), GetFileExInfoStandard, &data)) return 0;
    return (static_cast<unsigned long long>(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
}

bool Config::applyNamed(const std::string& name) {
    Settings out = settings;
    if (!namedSettings(name, out)) return false;
    settings = out;
    m_baseline = out;
    m_basePreset = name;
    return true;
}

bool Config::selectPreset(const std::string& name) {
    if (!applyNamed(name)) return false;
    m_mapLook = false; // your choice: it is your look from now on
    preset = name;
    if (autoMood && rememberMoodPick && mood != Mood::Unknown) moodPreset[static_cast<int>(mood)] = name;
    else if (autoMood) notePick();
    markDirty();
    return true;
}

Config::PackChoice& Config::packChoice(const std::string& environment) {
    for (auto& entry : packChoices) {
        if (!_stricmp(entry.first.c_str(), environment.c_str())) return entry.second;
    }
    packChoices.emplace_back(environment, PackChoice());
    return packChoices.back().second;
}

const Config::PackChoice* Config::findPackChoice(const std::string& environment) const {
    for (const auto& entry : packChoices) {
        if (!_stricmp(entry.first.c_str(), environment.c_str())) return &entry.second;
    }
    return nullptr;
}

void Config::setIntensity(Intensity level) {
    if (level < Intensity::Low || level >= Intensity::Count || level == intensity) return;
    intensity = level;
    markDirty();
    TMVS_LOG("config: intensity %s", intensityName(level));
    // The built-in preset in use, again at this level (it glides in like a chosen one). Your changes
    // (Custom), your own presets and a map's look stay.
    if (m_mapLook || preset == kCustomPreset || isUserPreset(preset)) return;
    applyNamed(preset);
}

void Config::notePick() {
    manualPick = true;
    m_pickMap = m_openMap; // none open: the next map opened takes it (onMapOpen)
    m_moodRecheck = false;
}

bool Config::revertToBase() {
    if (m_basePreset == kMapLookPreset) {
        // A map's look: its own look again.
        const bool enabled = settings.enabled;
        settings = m_baseline;
        settings.enabled = enabled;
        preset = kMapLookPreset;
        markDirty();
        return true;
    }
    if (!applyNamed(m_basePreset)) return false;
    m_mapLook = false;
    preset = m_basePreset;
    markDirty();
    TMVS_LOG("config: changes discarded, back to %s%s", preset.c_str(),
             !autoMood ? "" : (manualPick ? " (your pick, on this map)" : " (presets per map type stay on)"));
    return true;
}

void Config::onMapOpen(const std::string& uid) {
    if (uid == m_openMap) return;
    m_openMap = uid;
    if (uid.empty() || !manualPick) return; // the menu: a pick waits for the next map
    if (m_pickMap.empty()) {
        m_pickMap = uid; // picked with no map open: this map's
        return;
    }
    if (m_pickMap == uid) return; // the same map again (restart, its replay, the export)
    manualPick = false;
    m_pickMap.clear();
    m_moodRecheck = true; // this map's preset, also when its type is the last map's
    markDirty();
    TMVS_LOG("config: another map: the pick %s ends, presets per map type again", preset.c_str());
}

void Config::resumeMoodPresets() {
    if (!manualPick) return;
    manualPick = false;
    m_pickMap.clear();
    markDirty();
    TMVS_LOG("config: presets per map type again");
    // This map's own preset now (real night follows it, see relightOnSwitch).
    if (m_mapLook || preset == kCustomPreset || !autoMood || mood == Mood::Unknown) return;
    const std::string& p = moodPreset[static_cast<int>(mood)];
    if (!p.empty() && p != preset && applyNamed(p)) preset = p;
}

bool Config::saveUserPreset(const std::string& requested, const std::string& description) {
    const std::string name = sanitizeName(requested);
    if (name.empty() || isBuiltIn(name)) return false;
    CreateDirectoryW(m_presetDir.c_str(), nullptr);
    const std::wstring file = presetFile(name);
    // Saving over your preset keeps its line unless you wrote a new one.
    const std::string keep = description.empty() && isUserPreset(name) ? presetDescription(name) : description;
    // A new file, written in one go (it replaces the old one).
    IniFile ini;
    writeFields(settings, ini, L"Preset", false);
    if (!keep.empty()) ini.set(L"Info", L"Description", widen(keep).c_str());
    if (!ini.save(file)) TMVS_LOG("config: preset file can't be written (error %lu)", ini.error());
    scanUserPresets();
    TMVS_LOG("config: saved preset \"%s\"", name.c_str());
    // A new preset gets its picture; saving changes keeps the one it has.
    if (GetFileAttributesW(presetPicture(name).c_str()) == INVALID_FILE_ATTRIBUTES) requestPicture(name);
    m_mapLook = false;
    preset = name;
    m_baseline = settings;
    m_basePreset = name;
    if (autoMood && rememberMoodPick && mood != Mood::Unknown) moodPreset[static_cast<int>(mood)] = name;
    else if (autoMood) notePick();
    markDirty();
    return true;
}

void Config::deleteUserPreset(const std::string& name) {
    if (!isUserPreset(name)) return;
    DeleteFileW(presetFile(name).c_str());
    DeleteFileW(presetPicture(name).c_str());
    m_pictureVersion++;
    scanUserPresets();
    if (preset == name) preset = kCustomPreset; // keep the current look
    forgetBase(name);
    for (auto& mp : moodPreset) {
        if (mp == name) mp.clear();
    }
    markDirty();
}

// The look stays as Custom, but there is nothing to go back to: Vibrant is its base from now on, as after a restart.
void Config::forgetBase(const std::string& name) {
    if (m_ownPreset == name) m_ownPreset = kCustomPreset;
    if (m_ownBasePreset == name) {
        m_ownBasePreset = presetName(Preset::Vibrant);
        namedSettings(m_ownBasePreset, m_ownBaseline);
    }
    if (m_basePreset == name) {
        m_basePreset = presetName(Preset::Vibrant);
        namedSettings(m_basePreset, m_baseline);
    }
}

std::string Config::presetDescription(const std::string& name) const {
    if (!isUserPreset(name)) return {};
    wchar_t text[256] = {};
    GetPrivateProfileStringW(L"Info", L"Description", L"", text, 256, presetFile(name).c_str());
    return narrow(text);
}

void Config::setPresetDescription(const std::string& name, const std::string& description) {
    if (!isUserPreset(name)) return;
    // One line (the INI file has no line breaks), not longer than the card shows.
    std::string line;
    for (char ch : description) line += (ch == '\r' || ch == '\n' || ch == '\t') ? ' ' : ch;
    line = cutUtf8(line, 140);
    WritePrivateProfileStringW(L"Info", L"Description", line.empty() ? nullptr : widen(line).c_str(), presetFile(name).c_str());
}

std::wstring Config::presetPicture(const std::string& name) const {
    return m_presetDir + L"\\" + widen(name) + L".jpg";
}

void Config::requestPicture(const std::string& name) {
    if (!isUserPreset(name)) return;
    m_pictureRequest = name;
    m_pictureRequestTick = GetTickCount();
}

bool Config::takePictureRequest(std::string& name) {
    // The look glides to new values for a moment (smoothLook): wait until it is there.
    if (m_pictureRequest.empty() || GetTickCount() - m_pictureRequestTick < 900) return false;
    name = m_pictureRequest;
    m_pictureRequest.clear();
    return true;
}

void Config::onMoodDetected(Mood m) {
    if (m == Mood::Unknown || (m == mood && !m_moodRecheck)) return;
    m_moodRecheck = false;
    if (m != mood) {
        mood = m;
        markDirty();
        TMVS_LOG("config: map mood %s", moodName(m));
    }
    // The map's own look wins, and your own unsaved tweaks win over the mood presets: a map
    // change must not throw them away.
    if (m_mapLook || preset == kCustomPreset) return;
    if (manualPick) {
        TMVS_LOG("config: map mood %s: your pick %s stays", moodName(m), preset.c_str());
        return;
    }
    const std::string& p = moodPreset[static_cast<int>(m)];
    if (!autoMood || p.empty() || p == preset) return;
    if (applyNamed(p)) {
        preset = p;
        TMVS_LOG("config: map mood %s -> preset %s", moodName(m), p.c_str());
    }
}

// Your look, with the machine settings as they are now (they may change during a map look).
Settings Config::ownSettings() const {
    if (!m_mapLook) return settings;
    Settings own = m_ownSettings;
    const char* from = reinterpret_cast<const char*>(&settings);
    char* to = reinterpret_cast<char*>(&own);
    for (const Field& f : fields()) {
        if (!isSystemField(f)) continue;
        const size_t size = f.kind == Field::Bool ? sizeof(bool) : (f.kind == Field::Color ? sizeof(float) * 3 : sizeof(float));
        memcpy(to + f.offset, from + f.offset, size);
    }
    own.enabled = settings.enabled;
    own.debugView = settings.debugView;
    return own;
}

void Config::leaveMapLook() {
    if (!m_mapLook) return;
    settings = ownSettings();
    preset = m_ownPreset;
    m_baseline = m_ownBaseline;
    m_basePreset = m_ownBasePreset;
    m_mapLook = false;
    TMVS_LOG("config: back to your look (%s)", preset.c_str());
}

void Config::onMapComments(const std::string& comments) {
    m_mapComments = comments;
    Settings look = m_mapLook ? ownSettings() : settings;
    std::string base;
    if (!useMapLooks || !lookFromComments(comments, look, base)) {
        // Why a map shows no Author's Shader, for players who expected one.
        if (!comments.empty()) TMVS_LOG("config: map comments (%u characters), %s", static_cast<unsigned>(comments.size()),
                                        !useMapLooks ? "Author's Shaders are off" : "no Author's Shader in them");
        leaveMapLook();
        return;
    }
    if (!m_mapLook) {
        m_ownSettings = settings;
        m_ownPreset = preset;
        m_ownBaseline = m_baseline;
        m_ownBasePreset = m_basePreset;
    }
    look.enabled = settings.enabled;
    look.debugView = settings.debugView;
    settings = look;
    m_baseline = look;
    m_basePreset = kMapLookPreset;
    preset = kMapLookPreset;
    m_mapLook = true;
    TMVS_LOG("config: this map brings its own look (based on %s)", base.c_str());
}

void Config::setUseMapLooks(bool use) {
    if (use == useMapLooks) return;
    useMapLooks = use;
    markDirty();
    if (use) {
        onMapComments(m_mapComments);
    } else {
        leaveMapLook();
    }
}

std::string Config::mapTag() const {
    // The built-in preset closest to the current look keeps the line short.
    int best = 0;
    size_t fewest = SIZE_MAX;
    for (int i = 0; i < static_cast<int>(Preset::Custom); i++) {
        Settings base = settings;
        applyPreset(base, static_cast<Preset>(i));
        size_t differing = 0;
        for (const Field& f : fields()) {
            if (!isSystemField(f) && !sameValue(f, base, settings)) differing++;
        }
        if (differing < fewest) {
            fewest = differing;
            best = i;
        }
    }
    Settings base = settings;
    applyPreset(base, static_cast<Preset>(best));
    int index = 0;
    for (int i = 0; i < static_cast<int>(sizeof(kTagPresets) / sizeof(kTagPresets[0])); i++) {
        if (!strcmp(kTagPresets[i], presetName(static_cast<Preset>(best)))) index = i;
    }
    return compactTag(index, base, settings);
}

namespace {
// Where a "[TMVS:" code ends, `from` being behind the colon: after its ], with the line breaks pasting puts into it.
// Without one (cut off or edited by hand) only its first piece goes: what follows is the author's text.
size_t compactTagEnd(const std::string& text, size_t from) {
    const auto codeEnd = [&](bool spaces) {
        size_t i = from;
        while (i < text.size() && (isalnum(static_cast<unsigned char>(text[i])) || text[i] == '-' || text[i] == '_' ||
                                   (spaces && isspace(static_cast<unsigned char>(text[i]))))) i++;
        return i;
    };
    const size_t closed = codeEnd(true);
    return closed < text.size() && text[closed] == ']' ? closed + 1 : codeEnd(false);
}
} // namespace

std::string Config::withMapTag(const std::string& comments, const std::string& tag) {
    // The author's own text stays; an older tag of ours goes.
    std::string out = comments;
    std::string lower = out;
    for (char& ch : lower) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
    size_t at;
    while ((at = lower.find("[tmvs")) != std::string::npos) {
        size_t end = lower[at + 5] == ':' ? compactTagEnd(lower, at + 6) : lower.find_first_of("\r\n", at);
        if (end == std::string::npos) end = lower.size();
        out.erase(at, end - at);
        lower.erase(at, end - at);
    }
    while (!out.empty() && isspace(static_cast<unsigned char>(out.back()))) out.pop_back();
    return out.empty() ? tag : out + " " + tag;
}

void Config::markDirty() {
    if (!m_dirty) m_dirtySince = GetTickCount();
    m_dirty = true;
}

void Config::tick() {
    if (keys::takeChanged()) markDirty(); // a hotkey was rebound
    if (m_dirty && GetTickCount() - m_dirtySince > 1500) {
        // On the render thread, so the game stands still meanwhile. One read and one write of the
        // file (IniFile): a few ms. Until 1.4.0 it was about 160 WritePrivateProfileString calls,
        // each opening and rewriting the file: 125 ms, 1.3 s on a fresh file after a map load.
        LARGE_INTEGER started, ended, frequency;
        QueryPerformanceCounter(&started);
        save();
        QueryPerformanceCounter(&ended);
        QueryPerformanceFrequency(&frequency);
        const double took = 1000.0 * static_cast<double>(ended.QuadPart - started.QuadPart) / static_cast<double>(frequency.QuadPart);
        static int s_lines = 0;
        if (!m_dirty && s_lines < 50) {
            s_lines++;
            TMVS_LOG("config: settings.ini written in %.1f ms%s", took, took >= 50.0 ? " (the game waited)" : "");
        }
    }
}

void applyPreset(Settings& s, Preset preset) {
    const bool keepMSAA = s.disableGameMSAA;
    const bool keepDepth = s.readableGameDepth;
    const bool keepFx = s.disableGameFx;
    const bool keepMaterials = s.gameMaterials;
    const bool keepLegacyMaterials = s.legacyMaterials;
    const bool keepLegacyWetDirtRoads = s.legacyWetDirtRoads;
    const float keepLegacyGloss = s.legacyGloss;
    const bool keepNight = s.gameNight;
    const int keepMoon = s.engineMoon;
    const bool keepSkyClouds = s.gameSkyClouds;
    const bool keepClean = s.cleanHighlights;
    const bool keepCleanWater = s.cleanWater;
    const bool keepWaterFar = s.waterFarReflections;
    const bool keepSharpMirror = s.sharpWaterMirror;
    const bool keepOverlapFix = s.overlapFix;
    const bool keepEvenBlockLight = s.evenBlockLight;
    const bool keepRealisticClouds = s.realisticClouds;
    const bool keepGBuffer = s.gameGBuffer;
    const bool keepGameLight = s.gameLight;
    const bool keepMenuBars = s.shadeMenuBars;
    const bool keepHdr = s.gameHdr;
    const bool keepEngineLights = s.engineLights;
    const bool keepCasters = s.casterShadows;
    const bool keepCasterAlpha = s.casterAlphaTest;
    const bool keepEnabled = s.enabled;
    const bool keepAuto = s.autoQuality;
    const float keepTarget = s.targetFps;
    const float keepSound = s.weatherSound;
    const bool keepReplayOnly = s.cinematicOnlyInReplays;
    const Settings keepVideo = s; // the video export's settings (Video*) and VR's (Vr*): all of them belong to the installation
    const bool keepJitter = s.taaJitter;
    const int keepAntiAliasing = s.antiAliasing;
    const bool keepTaaOverlayFix = s.taaOverlayFix, keepTaaNoFxaa = s.taaNoFxaa, keepTaaRaw = s.taaRawSamples;
    const float keepTaaSharpen = s.taaSharpen, keepTaaCrisp = s.taaCrisp;
    const float keepScale = s.renderScale, keepFsrSharpness = s.fsrSharpness;
    const float keepTrail = s.neonTrail, keepTrailWidth = s.trailWidth, keepTrailDuration = s.trailDuration;
    const bool keepTrailTyres = s.trailTyres;
    const int keepTrailRuns = s.trailKeepRuns;
    float keepTrailColor[3];
    memcpy(keepTrailColor, s.trailColor, sizeof(keepTrailColor));
    if (preset == Preset::Custom) return;
    s = Settings();
    s.neonTrail = keepTrail;
    s.trailWidth = keepTrailWidth;
    s.trailDuration = keepTrailDuration;
    s.trailTyres = keepTrailTyres;
    s.trailKeepRuns = keepTrailRuns;
    memcpy(s.trailColor, keepTrailColor, sizeof(keepTrailColor));
    s.disableGameMSAA = keepMSAA;
    s.readableGameDepth = keepDepth;
    s.disableGameFx = keepFx;
    s.gameMaterials = keepMaterials;
    s.legacyMaterials = keepLegacyMaterials;
    s.legacyWetDirtRoads = keepLegacyWetDirtRoads;
    s.legacyGloss = keepLegacyGloss;
    s.gameNight = keepNight;
    s.engineMoon = keepMoon;
    s.gameSkyClouds = keepSkyClouds;
    s.cleanHighlights = keepClean;
    s.cleanWater = keepCleanWater;
    s.waterFarReflections = keepWaterFar;
    s.sharpWaterMirror = keepSharpMirror;
    s.overlapFix = keepOverlapFix;
    s.evenBlockLight = keepEvenBlockLight;
    s.realisticClouds = keepRealisticClouds;
    s.gameGBuffer = keepGBuffer;
    s.gameLight = keepGameLight;
    s.shadeMenuBars = keepMenuBars;
    s.gameHdr = keepHdr;
    s.engineLights = keepEngineLights;
    s.casterShadows = keepCasters;
    s.casterAlphaTest = keepCasterAlpha;
    s.enabled = keepEnabled;
    s.autoQuality = keepAuto;
    s.targetFps = keepTarget;
    s.weatherSound = keepSound;
    s.cinematicOnlyInReplays = keepReplayOnly;
    s.videoExportBest = keepVideo.videoExportBest;
    s.videoCodec = keepVideo.videoCodec;
    s.videoBitrate = keepVideo.videoBitrate;
    s.videoQuality = keepVideo.videoQuality;
    s.video10Bit = keepVideo.video10Bit;
    s.videoEncoder = keepVideo.videoEncoder;
    s.videoFfmpegPreset = keepVideo.videoFfmpegPreset;
    s.videoOwnFrames = keepVideo.videoOwnFrames;
    s.videoShutter = keepVideo.videoShutter;
    s.videoLensDof = keepVideo.videoLensDof;
    s.videoSoundRender = keepVideo.videoSoundRender;
    s.videoGrain = keepVideo.videoGrain;
    s.videoAspect = keepVideo.videoAspect;
    s.videoHdr = keepVideo.videoHdr;
    s.videoHdrPeak = keepVideo.videoHdrPeak;
    s.videoHdrWhite = keepVideo.videoHdrWhite;
    s.taaJitter = keepJitter;
    s.antiAliasing = keepAntiAliasing;
    s.ghostTint = keepVideo.ghostTint;
    memcpy(s.ghostColor, keepVideo.ghostColor, sizeof(s.ghostColor));
    s.ghostVisibility = keepVideo.ghostVisibility;
    s.msaaSamples = keepVideo.msaaSamples;
    s.anisotropy = keepVideo.anisotropy;
    s.roadSheenFix = keepVideo.roadSheenFix;
    s.legacyGameShadows = keepVideo.legacyGameShadows;
    s.legacyHdrClamp = keepVideo.legacyHdrClamp;
    s.msaaAlphaToCoverage = keepVideo.msaaAlphaToCoverage;
    // View distance and block detail are machine settings too: without these two lines every start (the load
    // applies the preset) and every preset change put them back to the game's (my test 2026-12-01: 1.5x gone).
    s.viewDistance = keepVideo.viewDistance;
    s.blockDetail = keepVideo.blockDetail;
    s.grassReach = keepVideo.grassReach;
    s.taaOverlayFix = keepTaaOverlayFix;
    s.taaNoFxaa = keepTaaNoFxaa;
    s.taaRawSamples = keepTaaRaw;
    s.taaSharpen = keepTaaSharpen;
    s.taaCrisp = keepTaaCrisp;
    s.renderScale = keepScale;
    s.fsrSharpness = keepFsrSharpness;
    // VR (Misc & VR) belongs to the installation too: a preset, and the load of settings.ini that
    // applies one, put them back to their defaults after every restart (wial663's test).
    s.vrEffects = keepVideo.vrEffects;
    s.vrComfort = keepVideo.vrComfort;
    s.vrQuality = keepVideo.vrQuality;
    s.vrTaa = keepVideo.vrTaa;
    s.vrLensDrops = keepVideo.vrLensDrops;
    s.vrLensDistance = keepVideo.vrLensDistance;
#ifdef TMVS_MANIAPLANET
    // ManiaPlanet: clear water at 0.6 (my game test); the splash stays off by default. Water look Game
    // (the game's water as it is): Calm is there to choose, off by default on TrackMania 2 (my pick for 2.1).
    s.waterClarity = 0.6f;
    s.waterSplash = 0.0f;
    s.waterLook = 0;
#endif
    switch (preset) {
        case Preset::Vibrant:
            // The Settings defaults are the base of every preset; Vibrant's own tuning on top.
            s.godRays = 2.0f;
            s.godRayDecay = 0.9f;
            s.fogDensity = 0.05f;
            s.neonLight = 0.45f;
            s.ambientTint = 0.0f;
            s.volumetricClouds = 0.5f;
            s.reflections = 0.65f;
            break;
        case Preset::Realistic:
            // TrackMania's own colours, only the light and the clouds are new: shadows, contact
            // shadows, bounce light and a little haze, in the colour of the game's sun.
            s.saturation = 0.93f;
            s.vibrance = 0.0f;
            s.temperature = 0.0f;
            s.tint = 0.0f;
            s.shadowTint = 0.0f;
            s.contrast = 1.06f;
            s.exposure = -0.23f;
            s.gameSunColor = 1.0f;
            s.sunColor[0] = 1.0f; s.sunColor[1] = 0.96f; s.sunColor[2] = 0.9f;
            s.skyColor[0] = 0.66f; s.skyColor[1] = 0.74f; s.skyColor[2] = 0.88f;
            s.sunLight = 0.55f;
            s.ambientTint = 0.45f;
            s.aoStrength = 1.1f;
            s.shadowStrength = 1.0f;
            s.globalIllumination = 0.7f;
            s.volumetricLight = 0.4f;
#ifndef TMVS_MANIAPLANET
            s.volumetricClouds = 0.5f; // the realistic ones (realclouds.h)
#endif
            s.skyEnhance = 0.0f;
            s.sunGlow = 0.4f;
            s.fogDensity = 0.2f;
            s.fogSunScatter = 0.5f;
            s.godRays = 1.55f;
            s.neonLight = 0.4f;
            s.highlightBoost = 2.5f;
            s.bloom = 0.05f;
            s.lensFlare = 0.0f;
            s.chromaticAberration = 0.0f;
            s.vignette = 0.12f;
            s.filmGrain = 0.0f;
            s.mowingStripes = 0.35f;
            break;
        case Preset::GoldenHour:
            s.volumetricLight = 1.0f;
            s.skyMode = 1;
            s.cloudAmount = 0.6f;
            // My test of 2026-11-29: a little less orange and haze, longer and stronger shafts at Extreme.
            // 2.1.1 (my ESWC test 2026-12-07, screen 445: creamy, the same orange everywhere): the warmth comes
            // from the sun's light on what it lights, not from a white balance over the whole image; the
            // shadows stay cool, the haze lies mostly toward the sun. Was: sun 1/0.78/0.52 at 0.75, haze 0.55
            // (scatter 1.4), vibrance 0.3, temperature 0.8, split toning 0.4.
            s.sunColor[0] = 1.0f; s.sunColor[1] = 0.74f; s.sunColor[2] = 0.46f;
            s.gameSunColor = 0.3f;
            // A low sun (my test 2026-12-07: SunElevation 15 in the game): our light, shadows and shafts from 15
            // degrees in the game's own compass direction (-1; the game's baked shading keeps its sun), and the
            // sky's colours as for 8 degrees, the orange I liked at that height, without its long shadows (7.5
            // was too pink, my test 2026-12-08).
            s.sunElevationOverride = 15.0f;
            s.sunAzimuthOverride = -1.0f;
            s.skyColorDrop = 7.0f;
            s.skyColor[0] = 0.5f; s.skyColor[1] = 0.62f; s.skyColor[2] = 1.0f;
            s.sunLight = 1.0f;
            s.ambientTint = 0.65f;
            s.shadowStrength = 0.75f;
            s.fogDensity = 0.3f;
            s.fogSunScatter = 1.8f;
            s.godRays = 1.9f;
            s.godRayDecay = 0.93f;
            s.sunGlow = 1.0f;
            s.bloom = 0.09f;
            s.lensFlare = 0.4f;
            s.reflections = 0.5f;
            s.contrast = 1.1f;
            s.saturation = 1.0f;   // 1.1 and temperature 0.75 until my test of 2026-10-17
            s.vibrance = 0.15f;
            s.temperature = 0.25f;
            s.shadowTint = 0.55f;
            s.vignette = 0.3f;
            break;
        case Preset::Dreamy:
            s.volumetricLight = 0.8f;
            s.sunColor[0] = 1.0f; s.sunColor[1] = 0.8f; s.sunColor[2] = 0.85f;
            s.skyColor[0] = 0.45f; s.skyColor[1] = 0.85f; s.skyColor[2] = 1.0f;
            s.gameSunColor = 0.3f;
            s.aoStrength = 0.7f;
            s.sunLight = 0.4f;
            s.ambientTint = 0.8f;
            s.fogDensity = 0.8f;
            s.fogSunScatter = 1.0f;
            s.skyEnhance = 0.8f;
            s.bloom = 0.2f;
            s.bloomRadius = 1.0f;
            s.godRays = 1.3f;
            s.contrast = 0.92f;
            s.saturation = 1.15f;
            s.vibrance = 0.35f;
            s.lift = 0.03f;
            s.temperature = 0.05f;
            s.tint = 0.25f;
            s.shadowTint = 0.8f;
            s.vignette = 0.2f;
            s.chromaticAberration = 0.08f;
            break;
        case Preset::Neon:
            s.skyMode = 2;
            s.borderGlow = 3.0f;    // night presets: the borders' neon shines (my pick)
            s.starAmount = 3.0f;    // night presets: every star
            s.skyColor[0] = 0.35f; s.skyColor[1] = 0.5f; s.skyColor[2] = 1.0f;
            s.aoStrength = 1.3f;
            s.ambientTint = 0.8f;
            s.highlightBoost = 3.0f;
            s.bloom = 0.4f;
            s.godRays = 2.0f;
            s.exposure = 1.5f;
            s.bloomRadius = 0.65f;
            s.globalIllumination = 1.0f; // 2 left grain around the car (my test, 2026-10-17)
            s.skyNight = 0.5f;
            s.skyBrightness = 1.0f;
            s.fogDensity = 0.6f;
            s.contrast = 1.08f;
            s.saturation = 1.08f;
            s.vibrance = 0.25f;
            s.temperature = -0.12f;
            s.shadowTint = 0.5f;
            s.vignette = 0.3f;
            s.chromaticAberration = 0.0f;
            s.filmGrain = 0.01f;
            s.neonLight = 0.35f;
            s.reflections = 0.8f;   // night: a sheen, not a mirror (a mirror doubled every lamp, boosted)
            break;
        case Preset::Horizon:
            s.skyMode = 3;      // black hole sky: the hole lights the stadium, Saturn next to it
            s.borderGlow = 3.0f;
            s.reflections = 0.8f;
            s.planetType = 0;
            s.planetView = 1;
            // Saturn and the black hole, both in view from the start screen.
            s.planetAzimuth = 20.0f;    // 150 and sky rotation 263 until my test of 2026-10-17
            s.planetElevation = 14.0f;
            s.skyRotation = 0.0f;
            s.skyNight = 0.5f;          // a set darkening instead of automatic (-1)
            s.skyEffectSize = 3.0f;
            s.blackHoleAzimuth = 145.5f;
            s.blackHoleElevation = 12.8f;
            s.planetSize = 1.0f;
            s.godRays = 1.35f;
            s.godRayDecay = 0.9f;
            s.neonLight = 0.35f;
            s.longShadows = 0.9f;
            s.shadowLength = 25.0f;
            s.starAmount = 3.0f;
            s.skyColor[0] = 0.3f; s.skyColor[1] = 0.48f; s.skyColor[2] = 1.0f;
            s.aoStrength = 1.4f;
            s.ambientTint = 0.7f;
            s.highlightBoost = 3.0f;
            s.fogDensity = 0.9f;
            s.bloom = 0.15f;
            s.contrast = 1.18f;
            s.saturation = 1.0f;
            s.vibrance = 0.15f;
            s.temperature = -0.05f;
            s.shadowTint = 0.6f;
            s.vignette = 0.45f;
            s.chromaticAberration = 0.0f;
            s.filmGrain = 0.015f;
            break;
        case Preset::Aurora:
            s.skyMode = 4;
            s.borderGlow = 3.0f;
            s.skyRotation = 150.0f;
            s.reflections = 0.8f;
            s.starAmount = 3.0f;
            s.skyColor[0] = 0.3f; s.skyColor[1] = 0.85f; s.skyColor[2] = 0.75f;
            s.ambientTint = 0.9f;
            s.highlightBoost = 4.0f;
            s.fogDensity = 0.5f;
            s.bloom = 0.11f;
            s.contrast = 1.08f;
            s.saturation = 1.15f;
            s.vibrance = 0.3f;
            s.temperature = -0.2f;
            s.tint = -0.15f;
            s.shadowTint = 0.6f;
            s.vignette = 0.3f;
            s.chromaticAberration = 0.0f;
            break;
        case Preset::Competition:
            s.volumetricLight = 0.0f;
            s.globalIllumination = 0.0f;
            s.aoStrength = 0.8f;
            s.shadowStrength = 0.4f;
            s.sunLight = 0.2f;
            s.ambientTint = 0.25f;
            s.fogDensity = 0.0f;
            s.godRays = 0.0f;
            s.sunGlow = 0.3f;
            s.bloom = 0.03f;
            s.lensFlare = 0.0f;
            s.chromaticAberration = 0.0f;
            s.vignette = 0.0f;
            s.filmGrain = 0.0f;
            s.autoExposure = 0.0f;
            s.contrast = 1.04f;
            s.saturation = 1.06f;
            s.vibrance = 0.2f;
            s.temperature = 0.0f;
            s.shadowTint = 0.0f;
            s.sharpen = 0.8f;
            s.neonLight = 0.45f;
            break;
        case Preset::Performance:
            s.volumetricLight = 0.0f;
            s.globalIllumination = 0.0f;
            // Same look, cheaper: fewer AO / shadow samples, no shafts, flare or extra passes.
            s.quality = 0;
            s.godRays = 0.75f;
            s.lensFlare = 0.0f;
            s.chromaticAberration = 0.0f;
            s.filmGrain = 0.0f;
            s.sharpen = 0.0f;
            s.longShadows = 0.0f;
            s.neonLight = 0.45f;
            s.grassDetail = 0.0f;
            s.taa = false;
            s.smaa = false; // FXAA: 0.15 - 0.25 ms cheaper at 1440p
            break;
        case Preset::RainyDay:
            s.volumetricLight = 0.0f;
            s.volumetricClouds = 1.0f;
            s.cloudCoverage = 0.95f;
            s.cloudHeight = 900.0f;
            s.wetness = 0.85f;
            s.rain = 0.7f;
            s.puddles = 0.4f;
            s.reflections = 0.9f;
            s.spray = 0.15f;
            s.wind = 0.6f;
            s.sunLight = 0.15f;
            s.shadowStrength = 0.3f;
            s.longShadows = 0.0f;
            s.ambientTint = 0.8f;
            s.skyColor[0] = 0.55f; s.skyColor[1] = 0.62f; s.skyColor[2] = 0.75f;
            s.fogDensity = 1.6f;
            s.fogSunScatter = 0.2f;
            s.godRays = 1.5f;
            s.godRayDecay = 0.9f;
            s.sunGlow = 0.2f;
            s.lensFlare = 0.0f;
            s.highlightBoost = 4.0f;
            s.neonLight = 1.0f;
            s.bloom = 0.1f;
            s.exposure = -0.15f;
            s.contrast = 1.04f;
            s.saturation = 0.85f;
            s.vibrance = 0.1f;
            s.temperature = -0.15f;
            s.shadowTint = 0.3f;
            s.vignette = 0.35f;
            break;
        case Preset::ReplayCinema:
            // 2.1.1, a film look instead of an effect stack (my test 2026-12-07: oversaturated and harsh,
            // above all on ESWC's saturated textures): highlights that roll off softly (the curve's shoulder
            // from 0.4) instead of hard contrast, less colour, warm light against cool shadows, a little haze
            // and light shafts, a light vignette, fine grain, no colour fringes. Motion blur as a 180 degree
            // shutter (half the frame's motion) and a light depth of field, both only in replays, intros and
            // the video export (CinematicOnlyInReplays).
            s.volumetricLight = 0.6f;
            s.aoStrength = 1.2f;
            s.sunLight = 0.7f;
            s.ambientTint = 0.7f;
            s.sunColor[0] = 1.0f; s.sunColor[1] = 0.86f; s.sunColor[2] = 0.68f;
            s.fogDensity = 0.4f;
            s.fogSunScatter = 1.2f;
            s.godRays = 0.9f;
            s.godRayDecay = 0.985f;
            s.bloom = 0.08f;
            s.lensFlare = 0.15f;
            s.reflections = 0.35f;
            s.motionBlur = 0.5f;
            s.depthOfField = 0.05f; // meant for replays: while driving, the auto focus sits on your car
            s.bokehSize = 10.0f;
            s.vignette = 0.18f;
            s.contrast = 1.02f;
            s.saturation = 0.9f;
            s.vibrance = 0.0f;
            s.toneKnee = 0.4f;
            s.temperature = 0.05f;
            s.shadowTint = 0.35f;
            s.filmGrain = 0.015f;
            s.chromaticAberration = 0.0f;
            break;
        case Preset::Storm:
            s.lensDrops = true;
            s.volumetricLight = 0.0f;
            // Overcast: the day map's sun is taken out like for a night sky, only darker grey.
            s.skyNight = 0.45f;
            s.volumetricClouds = 1.0f;
            s.cloudCoverage = 1.0f;
            s.cloudHeight = 650.0f;
            s.wetness = 1.0f;
            s.rain = 1.9f;
            s.puddles = 0.55f;
            s.reflections = 1.5f;
            s.lightning = 1.0f;
            s.spray = 0.45f; // from the tyres it reads as spray at 0.45 in my export
            s.wind = 0.9f;
            s.sunLight = 0.0f;
            s.shadowStrength = 0.1f;
            s.longShadows = 0.0f;
            s.ambientTint = 0.9f;
            s.skyColor[0] = 0.5f; s.skyColor[1] = 0.56f; s.skyColor[2] = 0.68f;
#ifdef TMVS_MANIAPLANET
            s.fogDensity = 5.0f; // ManiaPlanet: the storm closes in more
#else
            s.fogDensity = 2.2f;
#endif
            s.fogSunScatter = 0.0f;
            s.godRays = 0.0f;
            s.sunGlow = 0.0f;
            s.lensFlare = 0.0f;
            s.highlightBoost = 4.5f;
            s.neonLight = 1.3f;
            s.bloom = 0.12f;
            s.exposure = -0.3f;
            s.contrast = 1.1f;
            s.saturation = 0.78f;
            s.vibrance = 0.05f;
            s.temperature = -0.25f;
            s.shadowTint = 0.4f;
            s.vignette = 0.45f;
            s.chromaticAberration = 0.0f;
            s.filmGrain = 0.02f;
            break;
        case Preset::Snowstorm:
            // Overcast and bright: the light comes from everywhere, snow and haze glow white.
            s.skyNight = 0.2f;
            s.volumetricLight = 0.0f;
            s.volumetricClouds = 1.0f;
            s.cloudCoverage = 1.0f;
            s.cloudHeight = 600.0f;
            s.snow = 2.0f;
            s.snowCover = 0.0f;   // snow on the ground (SnowCover) can't follow the game's surfaces well: off, a snow texture pack does it better
            s.lensDrops = true;
            s.spray = 0.8f;
            s.wind = 1.0f;
            s.sunLight = 0.0f;
            s.shadowStrength = 0.15f;
            s.longShadows = 0.0f;
            s.aoStrength = 1.1f;
            s.ambientTint = 0.7f;
            s.skyColor[0] = 0.74f; s.skyColor[1] = 0.82f; s.skyColor[2] = 0.95f;
            s.fogDensity = 6.0f;
            s.fogHeightFalloff = 0.6f;
            s.fogSunScatter = 0.0f;
            s.hazeDistance = 0.5f;  // the blizzard closes in
            s.godRays = 0.0f;
            s.sunGlow = 0.0f;
            s.lensFlare = 0.0f;
            s.highlightBoost = 3.0f;
            s.neonLight = 0.8f;
            s.bloom = 0.1f;
            s.exposure = -0.3f;
            s.contrast = 1.04f;
            s.saturation = 0.72f;
            s.vibrance = 0.0f;
            s.temperature = -0.3f;
            s.shadowTint = 0.5f;
            s.vignette = 0.3f;
            s.chromaticAberration = 0.0f;
            s.filmGrain = 0.015f;
            s.autoExposure = 0.2f;  // a white world must not be pulled down to grey
            break;
        case Preset::Horror:
            // Black night: the game's lamps are taken out (Floodlights 0 removes the light its additive
            // draws add, the lamps' glow and their spill; the neon strips and every glow with them) and
            // what the game baked into the night is darkened by the night itself (Night darkening 1,
            // GameLight stays off). Only the car's headlights light the road, in thick fog. What a player gets has
            // some lamp light again and more fog: applyHorrorLevel. This stays the base of the map tags.
            s.skyMode = 2;
            s.starAmount = 0.5f;
            s.skyBrightness = 0.25f;
            s.skyNight = 1.0f;
            s.skyColor[0] = 0.12f; s.skyColor[1] = 0.17f; s.skyColor[2] = 0.3f;
            s.carHeadlights = 1.0f;
            s.carHeadlightRange = 90.0f;
            s.carHeadlightBeam = 0.5f;
            s.floodlights = 0.0f;
            s.borderGlow = 0.0f;
            s.lampGlare = 0.0f;
            s.lampHaze = 0.0f;
            s.neonLight = 0.0f;
            s.highlightBoost = 0.0f;
            s.volumetricLight = 0.0f;
            s.godRays = 0.0f;
            s.sunGlow = 0.0f;
            s.lensFlare = 0.0f;
            s.globalIllumination = 0.0f;
            s.shadowStrength = 0.0f;
            s.longShadows = 0.0f;
            s.aoStrength = 1.4f;
            s.ambientTint = 0.9f;
            s.fogDensity = 5.0f;
            s.fogHeightFalloff = 0.4f;
            s.hazeDistance = 0.6f;
            s.bloom = 0.1f;
            s.bloomRadius = 0.8f;
            s.exposure = -0.4f;
            s.autoExposure = 0.0f;  // the dark stays dark
            s.contrast = 1.12f;
            s.saturation = 0.6f;
            s.vibrance = 0.0f;
            s.temperature = -0.1f;
            s.shadowTint = 0.5f;
            s.vignette = 0.55f;
            s.chromaticAberration = 0.0f;
            s.filmGrain = 0.03f;
            s.reflections = 0.4f;
            break;
        case Preset::Night:
            // 2.0: a night to race in. The starry sky with its automatic darkening (as Aurora), the neon
            // borders a little brighter than the game's, soft glow, no heavy shafts or lens effects.
            // Players found Neon (exposure +1.5, glow 0.4, shafts 2) and Horizon (the black hole) too
            // strong to play with; this is the default night preset since 2.0.
            s.skyMode = 2;
            s.starAmount = 1.5f;
            s.skyColor[0] = 0.32f; s.skyColor[1] = 0.45f; s.skyColor[2] = 0.85f;
            s.borderGlow = 1.5f;
            s.neonLight = 0.35f;
            s.highlightBoost = 2.5f;
            s.bloom = 0.08f;
            s.bloomRadius = 0.8f;
            s.godRays = 0.5f;
            s.volumetricLight = 0.3f;
            s.fogSunScatter = 0.4f;
            s.sunGlow = 0.5f;
            s.lensFlare = 0.0f;
            s.chromaticAberration = 0.0f;
            s.filmGrain = 0.008f;
            s.vignette = 0.2f;
            s.aoStrength = 1.1f;
            s.ambientTint = 0.7f;
            s.contrast = 1.05f;
            s.saturation = 1.0f;
            s.vibrance = 0.15f;
            s.temperature = -0.1f;
            s.shadowTint = 0.35f;
            s.reflections = 0.5f;   // night: a sheen, not a mirror (as Neon)
            s.autoExposure = 0.3f;
            s.exposure = 0.9f;      // Neon's +1.5 halfway: the track stays readable under the darkened night (preview of capture 109)
            break;
        default:
            break;
    }
}

Config& Config::get() {
    static Config instance;
    return instance;
}

void Config::load() {
    m_path = log::dataDir() + L"\\settings.ini";
    m_presetDir = log::dataDir() + L"\\presets";
    scanUserPresets();
    const wchar_t* ini = m_path.c_str();
    wchar_t text[128];
    GetPrivateProfileStringW(L"General", L"Preset", L"", text, 128, ini);
    preset = presetFromText(text, "Vibrant");
    autoMood = GetPrivateProfileIntW(L"General", L"AutoMoodPresets", 1, ini) != 0;
    // Intensity (2.0): before the preset below is applied. A file without the key was written before
    // 2.0: High keeps its look (the space skies aside); a new installation starts at Medium.
    {
        const bool existing = GetFileAttributesW(ini) != INVALID_FILE_ATTRIBUTES;
        const int level = static_cast<int>(GetPrivateProfileIntW(L"General", L"Intensity", existing ? 2 : 1, ini));
        intensity = level >= 0 && level < static_cast<int>(Intensity::Count) ? static_cast<Intensity>(level) : Intensity::Medium;
    }
    useMapLooks = GetPrivateProfileIntW(L"General", L"UseMapLooks", 1, ini) != 0;
    // Until 1.3 the menu had a simple and an advanced view: advanced opens the studio.
    const int advanced = GetPrivateProfileIntW(L"General", L"AdvancedMenu", 0, ini) != 0 ? 2 : 0;
    menuPage = static_cast<int>(GetPrivateProfileIntW(L"General", L"MenuPage", advanced, ini));
    // [Windows]: Page=detached,minimized,keepOpen,x,y,w,h,opacity
    menuWindows.clear();
    {
        std::vector<wchar_t> section(32768);
        GetPrivateProfileSectionW(L"Windows", section.data(), static_cast<DWORD>(section.size()), ini);
        for (const wchar_t* line = section.data(); *line; line += wcslen(line) + 1) {
            const wchar_t* eq = wcschr(line, L'=');
            if (!eq || eq == line) continue;
            MenuWindow w;
            int det = 0, min = 0, keep = 0, opacity = 100;
            float x = 0, y = 0, width = 0, height = 0;
            if (swscanf(eq + 1, L"%d,%d,%d,%f,%f,%f,%f,%d", &det, &min, &keep, &x, &y, &width, &height, &opacity) != 8) continue;
            w.detached = det != 0;
            w.minimized = min != 0;
            w.keepOpen = keep != 0;
            w.x = x, w.y = y, w.w = width, w.h = height;
            w.opacity = opacity < 30 ? 30 : (opacity > 100 ? 100 : opacity);
            std::string key;
            for (const wchar_t* c = line; c < eq; c++) key += static_cast<char>(towlower(*c) & 0x7f);
            menuWindows[key] = w;
        }
    }
    hoverPreview = GetPrivateProfileIntW(L"General", L"HoverPreview", 1, ini) != 0;
    menuFull = GetPrivateProfileIntW(L"General", L"MenuFull", 0, ini) != 0;
    menuTheme = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"General", L"MenuTheme", 2, ini)), 0, 2);
    checkUpdates = GetPrivateProfileIntW(L"General", L"CheckForUpdates", 1, ini) != 0;
    hideForHorizon = GetPrivateProfileIntW(L"General", L"HideForHorizon", 1, ini) != 0;
    photoAuto = GetPrivateProfileIntW(L"General", L"PhotoAuto", 0, ini) != 0;
    photoHideHud = GetPrivateProfileIntW(L"General", L"PhotoHideHud", 1, ini) != 0;
    photoHideEditor = GetPrivateProfileIntW(L"General", L"PhotoHideEditor", 0, ini) != 0;
    photoHideCar = GetPrivateProfileIntW(L"General", L"PhotoHideCar", 0, ini) != 0;
    videoSmoothReplay = GetPrivateProfileIntW(L"General", L"VideoSmoothReplay", 0, ini) != 0;
    photoTiles = static_cast<int>(GetPrivateProfileIntW(L"General", L"PhotoTiles", 2, ini));
    photoTiles = photoTiles < 2 ? 2 : (photoTiles > 4 ? 4 : photoTiles);
    keepCaptures = std::max(0, static_cast<int>(GetPrivateProfileIntW(L"General", L"KeepCaptures", 20, ini)));
    photoDof = 0.5f;
    if (GetPrivateProfileStringW(L"General", L"PhotoDof", L"", text, 128, ini)) photoDof = static_cast<float>(_wtof(text));
    photoDof = photoDof < 0.0f ? 0.0f : (photoDof > 1.0f ? 1.0f : photoDof);
    splitPhotoLabels = GetPrivateProfileIntW(L"General", L"SplitPhotoLabels", 1, ini) != 0;
    mapFileNames = GetPrivateProfileIntW(L"General", L"MapFileNames", 1, ini) != 0;
    lutFile = GetPrivateProfileStringW(L"General", L"Lut", L"", text, 128, ini) ? narrow(text) : std::string();
    lutAmount = 1.0f;
    if (GetPrivateProfileStringW(L"General", L"LutAmount", L"", text, 128, ini)) lutAmount = static_cast<float>(_wtof(text));
    lutAmount = lutAmount < 0.0f ? 0.0f : (lutAmount > 1.0f ? 1.0f : lutAmount);
    // Resource packs: the keys are the environments found when they were chosen.
    packReplaceMapMod = GetPrivateProfileIntW(L"ResourcePacks", L"ReplaceMapMod", 1, ini) != 0;
    packChoices.clear();
    {
        std::vector<wchar_t> section(32768);
        const DWORD n = GetPrivateProfileSectionW(L"ResourcePacks", section.data(), static_cast<DWORD>(section.size()), ini);
        for (const wchar_t* line = section.data(); n && *line; line += wcslen(line) + 1) {
            const wchar_t* eq = wcschr(line, L'=');
            if (!eq) continue;
            std::wstring key(line, eq), value(eq + 1);
            if (key == L"ReplaceMapMod") continue;
            const size_t dot = key.find(L'.');
            PackChoice& choice = packChoice(narrow(key.substr(0, dot)));
            const std::string chosen = narrow(value);
            if (dot == std::wstring::npos) {
                choice.all = chosen;
            } else if (key.compare(dot + 1, std::wstring::npos, L"PerMood") == 0) {
                choice.perMood = _wtoi(value.c_str()) != 0;
            } else {
                for (int i = 0; i < static_cast<int>(Mood::Count); i++) {
                    if (key.compare(dot + 1, std::wstring::npos, kPackMoodKeys[i]) == 0) choice.mood[i] = chosen;
                }
            }
        }
    }
    rememberMoodPick = GetPrivateProfileIntW(L"General", L"RememberMoodPick", 0, ini) != 0;
    copyGameTarget = GetPrivateProfileIntW(L"Debug", L"CopyGameTarget", 1, ini) != 0;
    copyPastMods = GetPrivateProfileIntW(L"Debug", L"CopyPastMods", 1, ini) != 0;
    lateCopy = GetPrivateProfileIntW(L"Debug", L"LateCopy", 1, ini) != 0;
    roadHorizonDamp = GetPrivateProfileIntW(L"Debug", L"RoadHorizonDamp", 1, ini) != 0;
    manualPick = GetPrivateProfileIntW(L"General", L"ManualPick", 0, ini) != 0;
    menuSections = static_cast<int>(GetPrivateProfileIntW(L"General", L"MenuSections", 0, ini));
    for (int i = 0; i < static_cast<int>(Mood::Count); i++) {
        if (GetPrivateProfileStringW(L"General", kMoodKeys[i], L"", text, 128, ini)) moodPreset[i] = presetFromText(text, moodPreset[i]);
    }
    // The mood of the last map: restarting on the same kind of map keeps your current look.
    const int lastMood = static_cast<int>(GetPrivateProfileIntW(L"General", L"LastMood", -1, ini));
    mood = lastMood >= 0 && lastMood < static_cast<int>(Mood::Count) ? static_cast<Mood>(lastMood) : Mood::Unknown;

    settings.enabled = GetPrivateProfileIntW(L"General", L"Enabled", 1, ini) != 0;
    settings.disableGameMSAA = GetPrivateProfileIntW(L"Settings", L"DisableGameMSAA", 1, ini) != 0;
    settings.readableGameDepth = GetPrivateProfileIntW(L"Settings", L"ReadableGameDepth", 1, ini) != 0;
#ifdef TMVS_MANIAPLANET
    // TrackMania 2: off by default (the engine's bloom stays, its lamps need it; not in its menu).
    settings.disableGameFx = GetPrivateProfileIntW(L"Settings", L"DisableGameFX", 0, ini) != 0;
#else
    settings.disableGameFx = GetPrivateProfileIntW(L"Settings", L"DisableGameFX", 1, ini) != 0;
#endif
    settings.gameMaterials = GetPrivateProfileIntW(L"Settings", L"GameMaterials", 1, ini) != 0;
    settings.legacyMaterials = GetPrivateProfileIntW(L"Settings", L"LegacyMaterials", 1, ini) != 0;
    settings.legacyWetDirtRoads = GetPrivateProfileIntW(L"Settings", L"LegacyWetDirtRoads", 1, ini) != 0;
    {
        wchar_t gloss[32];
        GetPrivateProfileStringW(L"Settings", L"LegacyGloss", L"0.25", gloss, 32, ini);
        const float g = static_cast<float>(_wtof(gloss));
        settings.legacyGloss = std::isfinite(g) ? std::clamp(g, 0.0f, 1.0f) : 0.25f;
    }
    settings.gameNight = GetPrivateProfileIntW(L"Settings", L"GameNight", 1, ini) != 0;
    settings.engineMoon = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"EngineMoon", 1, ini));
    if (settings.engineMoon < 0 || settings.engineMoon > 2) settings.engineMoon = 1;
    settings.gameSkyClouds = GetPrivateProfileIntW(L"Settings", L"GameSkyClouds", 0, ini) != 0;
    settings.cleanHighlights = GetPrivateProfileIntW(L"Settings", L"CleanHighlights", 1, ini) != 0;
    settings.cleanWater = GetPrivateProfileIntW(L"Settings", L"CleanWater", 1, ini) != 0;
    settings.waterFarReflections = GetPrivateProfileIntW(L"Settings", L"WaterFarReflections", 1, ini) != 0;
    settings.sharpWaterMirror = GetPrivateProfileIntW(L"Settings", L"SharpWaterMirror", 1, ini) != 0;
    settings.overlapFix = GetPrivateProfileIntW(L"Settings", L"OverlapFix", 1, ini) != 0;
    settings.realisticClouds = GetPrivateProfileIntW(L"Settings", L"RealisticClouds", 1, ini) != 0;
    settings.evenBlockLight = GetPrivateProfileIntW(L"Settings", L"EvenBlockLight", 1, ini) != 0;
    settings.gameGBuffer = GetPrivateProfileIntW(L"Settings", L"GameGBuffer", 0, ini) != 0;
    settings.gameLight = GetPrivateProfileIntW(L"Settings", L"GameLight", 0, ini) != 0;
    settings.shadeMenuBars = GetPrivateProfileIntW(L"Settings", L"ShadeMenuBars", 1, ini) != 0;
    settings.vrEffects = GetPrivateProfileIntW(L"Settings", L"VrEffects", 0, ini) != 0;
    settings.vrComfort = GetPrivateProfileIntW(L"Settings", L"VrComfort", 1, ini) != 0;
    settings.vrQuality = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"VrQuality", 1, ini));
    if (settings.vrQuality < 0 || settings.vrQuality > 2) settings.vrQuality = 1;
    settings.vrTaa = GetPrivateProfileIntW(L"Settings", L"VrTaa", 0, ini) != 0;
    settings.vrLensDrops = GetPrivateProfileIntW(L"Settings", L"VrLensDrops", 1, ini) != 0;
    {
        wchar_t value[32];
        if (GetPrivateProfileStringW(L"Settings", L"VrLensDistance", L"", value, 32, ini))
            settings.vrLensDistance = std::clamp(static_cast<float>(_wtof(value)), 0.0f, 3.0f);
    }
    settings.gameHdr = GetPrivateProfileIntW(L"Settings", L"GameHdr", 1, ini) != 0;
    settings.engineLights = GetPrivateProfileIntW(L"Settings", L"EngineLights", 1, ini) != 0;
    settings.casterShadows = GetPrivateProfileIntW(L"Settings", L"CasterShadows", 1, ini) != 0;
    settings.casterAlphaTest = GetPrivateProfileIntW(L"Settings", L"CasterAlphaTest", 1, ini) != 0;
    settings.autoQuality = GetPrivateProfileIntW(L"Settings", L"AutoQuality", 1, ini) != 0;
    wchar_t target[32] = {};
    if (GetPrivateProfileStringW(L"Settings", L"TargetFPS", L"", target, 32, ini)) settings.targetFps = static_cast<float>(_wtof(target));
    if (GetPrivateProfileStringW(L"Settings", L"WeatherSound", L"", target, 32, ini)) settings.weatherSound = static_cast<float>(_wtof(target));
    settings.cinematicOnlyInReplays = GetPrivateProfileIntW(L"Settings", L"CinematicOnlyInReplays", 1, ini) != 0;
    settings.videoExportBest = GetPrivateProfileIntW(L"Settings", L"VideoExportBest", 1, ini) != 0;
    settings.videoCodec = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"VideoCodec", 1, ini));
    if (settings.videoCodec < 0 || settings.videoCodec > 3) settings.videoCodec = 1;
    if (GetPrivateProfileStringW(L"Settings", L"VideoBitrate", L"", target, 32, ini)) settings.videoBitrate = static_cast<float>(_wtof(target));
    settings.videoQuality = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Settings", L"VideoQuality", 80, ini)), 0, 100);
    settings.video10Bit = GetPrivateProfileIntW(L"Settings", L"Video10Bit", 0, ini) != 0;
    settings.videoEncoder = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Settings", L"VideoEncoder", 0, ini)), 0, 1);
    settings.videoFfmpegPreset = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Settings", L"VideoFfmpegPreset", 1, ini)), 0, 2);
    settings.videoOwnFrames = GetPrivateProfileIntW(L"Settings", L"VideoOwnFrames", 1, ini) != 0;
    if (GetPrivateProfileStringW(L"Settings", L"VideoShutter", L"", target, 32, ini)) {
        settings.videoShutter = std::clamp(static_cast<float>(_wtof(target)), 45.0f, 360.0f);
    }
    settings.videoLensDof = GetPrivateProfileIntW(L"Settings", L"VideoLensDof", 1, ini) != 0;
    settings.videoSoundRender = GetPrivateProfileIntW(L"Settings", L"VideoSoundRender", 1, ini) != 0;
    if (GetPrivateProfileStringW(L"Settings", L"VideoGrain", L"", target, 32, ini)) {
        settings.videoGrain = std::clamp(static_cast<float>(_wtof(target)), 0.0f, 1.0f);
    }
    settings.videoAspect = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Settings", L"VideoAspect", 0, ini)), 0, 2);
    settings.videoHdr = GetPrivateProfileIntW(L"Settings", L"VideoHdr", 0, ini) != 0;
    if (GetPrivateProfileStringW(L"Settings", L"VideoHdrPeak", L"", target, 32, ini)) {
        settings.videoHdrPeak = std::clamp(static_cast<float>(_wtof(target)), 400.0f, 4000.0f);
    }
    if (GetPrivateProfileStringW(L"Settings", L"VideoHdrWhite", L"", target, 32, ini)) {
        settings.videoHdrWhite = std::clamp(static_cast<float>(_wtof(target)), 100.0f, 400.0f);
    }
    settings.taaJitter = GetPrivateProfileIntW(L"Settings", L"TAAJitter", 1, ini) != 0;
    // Anti-aliasing: Off or On (SMAA). 2 (Best, the TAA of the 2.0 test builds) is On now. A file from before
    // the choice (it names TAA or FXAA) is On with either of them, else Off. A new file starts On.
    if (GetPrivateProfileStringW(L"Settings", L"AntiAliasing", L"", target, 32, ini)) {
        settings.antiAliasing = _wtoi(target) > 0 ? 1 : 0;
    } else if (GetPrivateProfileStringW(L"Settings", L"TAA", L"", target, 32, ini) || GetPrivateProfileStringW(L"Settings", L"FXAA", L"", target, 32, ini)) {
        settings.antiAliasing = settings.taa || settings.fxaa ? 1 : 0;
    }
    // On's MSAA (Anti-aliasing quality): 2, 4 or 8 samples, below 2 SMAA only; alpha to coverage with it.
    settings.msaaSamples = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Settings", L"MSAASamples", 4, ini)), 0, 8);
    settings.anisotropy = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Settings", L"TextureFiltering", 0, ini)), 0, 16);
    settings.roadSheenFix = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Settings", L"RoadSheenFix", 1, ini)), 0, 1);
    settings.legacyGameShadows = GetPrivateProfileIntW(L"Settings", L"LegacyGameShadows", 0, ini) != 0;
    settings.legacyHdrClamp = GetPrivateProfileIntW(L"Settings", L"LegacyHdrClamp", 1, ini) != 0;
    settings.msaaAlphaToCoverage = GetPrivateProfileIntW(L"Settings", L"MSAAAlphaToCoverage", 1, ini) != 0;
    settings.viewDistance = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Settings", L"ViewDistance", 0, ini)), 0, 4);
    settings.blockDetail = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Settings", L"BlockDetail", 0, ini)), 0, 4);
    settings.grassReach = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Settings", L"GrassReach", 0, ini)), 0, 3);
    settings.taaOverlayFix = GetPrivateProfileIntW(L"Settings", L"TAAOverlayFix", 1, ini) != 0;
    settings.taaNoFxaa = GetPrivateProfileIntW(L"Settings", L"TAANoFXAA", 1, ini) != 0;
    settings.taaRawSamples = GetPrivateProfileIntW(L"Settings", L"TAARawSamples", 0, ini) != 0;
    if (GetPrivateProfileStringW(L"Settings", L"TAASharpen", L"", target, 32, ini)) settings.taaSharpen = std::clamp(static_cast<float>(_wtof(target)), 0.0f, 1.0f);
    if (GetPrivateProfileStringW(L"Settings", L"TAACrisp", L"", target, 32, ini)) settings.taaCrisp = std::clamp(static_cast<float>(_wtof(target)), 0.0f, 1.0f);
    if (GetPrivateProfileStringW(L"Settings", L"RenderScale", L"", target, 32, ini)) {
        settings.renderScale = std::clamp(static_cast<float>(_wtof(target)), 0.5f, 1.0f);
    }
    if (GetPrivateProfileStringW(L"Settings", L"FsrSharpness", L"", target, 32, ini)) {
        settings.fsrSharpness = std::clamp(static_cast<float>(_wtof(target)), 0.0f, 1.0f);
    }
    keys::load(ini);
    readFields(settings, ini, L"Settings", true, true);
    // Ghost colour before its switch (GhostColor / GhostVisibility only): white or visibility 0 was the game's
    // ghost, so Off; a colour with a visibility was a tint, so On.
    if (!GetPrivateProfileStringW(L"Settings", L"GhostTint", L"", target, 32, ini)) {
        const bool had = GetPrivateProfileStringW(L"Settings", L"GhostColor", L"", target, 32, ini) > 0;
        const bool white = settings.ghostColor[0] >= 0.999f && settings.ghostColor[1] >= 0.999f && settings.ghostColor[2] >= 0.999f;
        settings.ghostTint = had && !white && settings.ghostVisibility > 0.0f;
        if (had && (white || settings.ghostVisibility <= 0.0f)) {
            const Settings defaults;
            memcpy(settings.ghostColor, defaults.ghostColor, sizeof(settings.ghostColor));
            settings.ghostVisibility = defaults.ghostVisibility;
        }
    }
    if (preset == kCustomPreset) {
        // Your changes, on top of the preset they started from.
        GetPrivateProfileStringW(L"General", L"BasePreset", L"Vibrant", text, 128, ini);
        m_basePreset = presetFromText(text, "Vibrant");
        applyPreset(settings, Preset::Vibrant);
        m_baseline = settings;
        if (!namedSettings(m_basePreset, m_baseline)) m_basePreset = "Vibrant";
        // A setting the file lacks (new since it was saved) comes from that preset, not from Vibrant.
        settings = m_baseline;
        readFields(settings, ini, L"Settings", false);
    } else if (!applyNamed(preset)) {
        preset = "Vibrant";
        applyNamed(preset);
    }
    // 1.5 and older wrote no version: their file is read as it is (2.0 changed no key's meaning).
    m_settingsVersionRead = static_cast<int>(GetPrivateProfileIntW(L"General", L"SettingsVersion", 1, ini));
    if (m_settingsVersionRead < kSettingsVersion && GetFileAttributesW(ini) != INVALID_FILE_ATTRIBUTES) {
        TMVS_LOG("config: settings.ini from 1.5 or older (no SettingsVersion): taken over as it is, version %d written with the next save",
                 kSettingsVersion);
    }
    if (m_shadersBlocked) {
        m_enabledKept = settings.enabled;
        settings.enabled = false;
    }
    m_dirty = false;
}

void Config::setShadersBlocked(bool blocked) {
    if (blocked == m_shadersBlocked) return;
    m_shadersBlocked = blocked;
    if (blocked) {
        m_enabledKept = settings.enabled;
        settings.enabled = false;
    } else {
        settings.enabled = m_enabledKept;
    }
    TMVS_LOG("config: effects %s (the TMVS module %s; settings.ini keeps Enabled=%d)", blocked ? "off" : "back", blocked ? "is off" : "is on",
             m_enabledKept ? 1 : 0);
}

void Config::save() {
    if (m_path.empty()) m_path = log::dataDir() + L"\\settings.ini";
    // Read once, change in memory, write once: keys and sections the mod doesn't know, comments and
    // the file's order stay as they are.
    IniFile ini;
    ini.load(m_path);
    // A map's look is never saved as yours.
    const Settings own = ownSettings();
    ini.set(L"General", L"Preset", widen(m_mapLook ? m_ownPreset : preset).c_str());
    ini.set(L"General", L"BasePreset", widen(m_mapLook ? m_ownBasePreset : m_basePreset).c_str());
    ini.set(L"General", L"Enabled", (m_shadersBlocked ? m_enabledKept : settings.enabled) ? L"1" : L"0");
    {
        wchar_t version[8];
        swprintf(version, 8, L"%d", kSettingsVersion);
        ini.set(L"General", L"SettingsVersion", version);
    }
    ini.set(L"General", L"AutoMoodPresets", autoMood ? L"1" : L"0");
    {
        wchar_t level[8];
        swprintf(level, 8, L"%d", static_cast<int>(intensity));
        ini.set(L"General", L"Intensity", level);
    }
    ini.set(L"General", L"UseMapLooks", useMapLooks ? L"1" : L"0");
    wchar_t page[16];
    swprintf(page, 16, L"%d", menuPage);
    ini.set(L"General", L"MenuPage", page);
    for (const auto& entry : menuWindows) {
        const MenuWindow& w = entry.second;
        wchar_t value[160];
        swprintf(value, 160, L"%d,%d,%d,%.0f,%.0f,%.0f,%.0f,%d", w.detached ? 1 : 0, w.minimized ? 1 : 0, w.keepOpen ? 1 : 0, w.x, w.y, w.w, w.h,
                 w.opacity);
        ini.set(L"Windows", widen(entry.first).c_str(), value);
    }
    ini.set(L"General", L"HoverPreview", hoverPreview ? L"1" : L"0");
    ini.set(L"General", L"MenuFull", menuFull ? L"1" : L"0");
    ini.set(L"General", L"MenuTheme", std::to_wstring(menuTheme).c_str());
    ini.set(L"General", L"CheckForUpdates", checkUpdates ? L"1" : L"0");
    ini.set(L"General", L"HideForHorizon", hideForHorizon ? L"1" : L"0");
    ini.set(L"General", L"PhotoAuto", photoAuto ? L"1" : L"0");
    ini.set(L"General", L"PhotoHideHud", photoHideHud ? L"1" : L"0");
    ini.set(L"General", L"PhotoHideEditor", photoHideEditor ? L"1" : L"0");
    ini.set(L"General", L"PhotoHideCar", photoHideCar ? L"1" : L"0");
    ini.set(L"General", L"VideoSmoothReplay", videoSmoothReplay ? L"1" : L"0");
    wchar_t photo[32];
    swprintf(photo, 32, L"%d", photoTiles);
    ini.set(L"General", L"PhotoTiles", photo);
    swprintf(photo, 32, L"%.2f", photoDof);
    ini.set(L"General", L"PhotoDof", photo);
    swprintf(photo, 32, L"%d", keepCaptures);
    ini.set(L"General", L"KeepCaptures", photo);
    ini.set(L"General", L"SplitPhotoLabels", splitPhotoLabels ? L"1" : L"0");
    ini.set(L"General", L"MapFileNames", mapFileNames ? L"1" : L"0");
    ini.set(L"General", L"Lut", widen(lutFile).c_str());
    swprintf(photo, 32, L"%.2f", lutAmount);
    ini.set(L"General", L"LutAmount", photo);
    ini.set(L"General", L"RememberMoodPick", rememberMoodPick ? L"1" : L"0");
    ini.set(L"General", L"ManualPick", manualPick ? L"1" : L"0");
    if (!packChoices.empty() || !packReplaceMapMod) ini.set(L"ResourcePacks", L"ReplaceMapMod", packReplaceMapMod ? L"1" : L"0");
    for (const auto& entry : packChoices) {
        const std::wstring env = widen(entry.first);
        ini.set(L"ResourcePacks", env.c_str(), widen(entry.second.all).c_str());
        ini.set(L"ResourcePacks", (env + L".PerMood").c_str(), entry.second.perMood ? L"1" : L"0");
        for (int i = 0; i < static_cast<int>(Mood::Count); i++) {
            ini.set(L"ResourcePacks", (env + L"." + kPackMoodKeys[i]).c_str(), widen(entry.second.mood[i]).c_str());
        }
    }
    wchar_t sections[16];
    swprintf(sections, 16, L"%d", menuSections);
    ini.set(L"General", L"MenuSections", sections);
    for (int i = 0; i < static_cast<int>(Mood::Count); i++) {
        ini.set(L"General", kMoodKeys[i], moodPreset[i].empty() ? L"Keep" : widen(moodPreset[i]).c_str());
    }
    wchar_t value[16];
    swprintf(value, 16, L"%d", static_cast<int>(mood));
    ini.set(L"General", L"LastMood", value);
    writeFields(own, ini, L"Settings", true);
    keys::save(ini);
    if (saveExtra) saveExtra(ini);
    if (ini.save(m_path)) {
        m_dirty = false;
        return;
    }
    // Locked (an editor, a virus scanner): stays dirty and tick() tries again in 1.5 s.
    m_dirtySince = GetTickCount();
    static bool s_said = false;
    if (!s_said) {
        s_said = true;
        TMVS_LOG("config: settings.ini can't be written (error %lu), trying again", ini.error());
    }
}

} // namespace tmshaders
