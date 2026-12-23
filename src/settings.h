#pragma once
#include <string>

namespace tmshaders {

enum class DebugView : int {
    None = 0,
    Depth,
    Normals,
    AmbientOcclusion,
    SunShadows,
    GodRays,
    Bloom,
    LongShadows,
    Count
};

// Every tunable of the post pipeline. Presets fill this struct; the overlay edits it.
struct Settings {
    bool enabled = true;
    int debugView = 0;

    // Game integration
    bool disableGameMSAA = true; // required for the depth buffer; post AA replaces it
    int quality = 2;               // 0 low, 1 medium, 2 high (sample counts)
    bool readableGameDepth = true; // also hook the game's own depth buffers (menus, replay/video export)
    bool gameMaterials = true;     // lamps, cars, glass and grass from the game's own materials (not guessed from pixels)
    bool legacyMaterials = true;   // ESWC, Sunrise, Original: grass, dirt, sand, snow and rock told by their textures get no reflections or wet look
    bool legacyWetDirtRoads = true; // with it: dirt roads (Original's Rally) get the wet sheen and puddles as Forever's dirt (no dry mirror); off: dry like the grass
    float legacyGloss = 0.25f;      // ESWC, Sunrise, Original and United's environments other than Stadium: share of the preset's dry reflection (Reflections) their roads get, a sheen instead of a mirror; 1 = as up to 1.7
    bool gameSkyClouds = false;    // a look with its own sky or clouds: the game's clouds stay, under night skies also the sunset in the sea
    bool gameNight = true;         // night skies over day maps: the game lights the map at midnight (map load), no baked sun
    int engineMoon = 1;            // night maps under the black hole: the game's moon 0 as it is, 1 shines from the black hole (lightmap, specular, car), 2 off (ambient and lamps stay)
    bool disableGameFx = true;     // skip the game's bloom and colour filter (launcher "FX") while the mod shades (TrackMania 2: off, config.cpp)
    bool gameHdr = true;           // the game draws its 3D image into a float target: light above 1.0 keeps its texture (car body, floodlit white)
    bool engineLights = true;      // with GameHdr: light sources as the game draws them (lamp materials, its additive glows), nothing guessed from the image
    bool cleanHighlights = true;   // the game's clipped white maps to one smooth result (no frost on floodlit surfaces); off = as up to 1.4.0-preview
    bool casterShadows = true;     // long shadows from a light-space map of the game's own static meshes (casters.cpp)
    bool casterAlphaTest = true;   // CasterShadows also keeps alpha-tested meshes (fences, grids) and draws them with the game's alpha test: lattice shadows; off = they cast none
    bool vrComfort = true;         // VR eyes: no motion blur, depth of field, vignette, film grain, lens flares or colour fringes
    int vrQuality = 1;             // VR eyes (each costs a frame of effects): 0 full, 1 balanced, 2 fast (AutoQuality's cuts, see applyVrQuality)
    bool vrTaa = false;            // VR eyes: TAA (each eye has its own history, Pipeline::selectEye; experimental)
    bool vrLensDrops = true;       // VR eyes: rain drops and snow flakes on a plane in front of the eyes (Stadium: on the lens)
    float vrLensDistance = 0.75f;  // that plane's distance (m); 0 = on each eye's lens
    bool vrEffects = false;        // the VR mod (TrackMania Forever OpenXR) handed over its device: shade each eye (else only the menu); read at the game's start
    bool shadeMenuBars = true;     // replay menu: the rows under its bars show the shaded image (mirrored); off = black (never leftovers of earlier frames)
    bool cleanWater = true;        // the game's water mirrors only what it can see, unblurred (no blotches of the ramps over it); off = as before
    bool sharpWaterMirror = true;  // the game's own mirror image on its water (SeaRenderReflection, 512x512) drawn at up to 4x its size, at most the screen's height (plugin.cpp)
    // Ghost cars (the game draws them see-through): a colour for their glass and how much of them shows.
    // White and 0 = as the game draws them; a colour with visibility 0 shows them at 0.5.
    bool ghostTint = false;        // Ghost colour On: the ghosts drawn in ghostColor; Off: exactly the game's ghost, nothing touched
    float ghostColor[3] = {1.0f, 0.25f, 0.2f};
    float ghostVisibility = 0.5f;  // with ghostTint: 0 faint .. 1 strong (0.5 about the game's brightness)
    bool overlapFix = true;        // TMUnlimiter maps: of blocks overlapping at the same height the one placed last wins (a depth bias in plugin.cpp), no flickering stripes
    bool realisticClouds = true;   // fair weather: the realistic clouds (realclouds.h); off: the plain layer, about 0.9 ms cheaper at 1440p on an RTX 2080 Ti
    bool evenBlockLight = true;    // sunset and night maps: platform floors whose light the game's lightmap holds twice (blocklight.cpp)
    bool waterFarReflections = true; // with CleanWater: the water's reflection is traced to the screen's edge (stands, masts and gates across a pool), not 40-120 m; off = as up to 1.4.0-preview
    bool gameGBuffer = false;      // the game's material shaders also write their normal (gbufpatch.cpp): AO, shadows, reflections and light on the real normal (needs GameHdr; patched from the start)
    bool gameLight = false;        // ... and the light they lit each surface with (COLOR2): under a night sky the darkening and tint step back where the game's lamps light a surface, by that light, not by the image (needs GameHdr and EngineLights; patched from the start)
    // Neon light trail behind the car, kept for the whole run (0 = off).
    float neonTrail = 0.0f;
    float trailColor[3] = {0.1f, 0.65f, 1.0f};
    float trailWidth = 0.2f;       // m
    bool trailTyres = true;        // two lines from the rear tyres, else one from the middle
    float trailDuration = 0.0f;    // s until a piece fades out, 0 = the whole run
    int trailKeepRuns = 0;         // earlier runs still drawn (dimmer) after a restart, 0 = only this one
    bool taaJitter = true;          // TAA samples a different sub-pixel spot every frame (sharper, smoother)
    int antiAliasing = 1;           // Anti-aliasing: 0 off, 1 on (MSAA where it works, else SMAA); applyAntiAliasing() sets the switches below from it
    // The samples of On's MSAA (2, 4 or 8 in the menu, Anti-aliasing quality; 0 or 1 in settings.ini = SMAA
    // only; a machine setting, kept by presets; a change applies at the next frame) and alpha to coverage
    // for alpha-tested draws (fences, grids, leaves) with it (not in the menu).
    int msaaSamples = 4;
    // Texture filtering: anisotropic filtering forced on the game's own textures in the main camera
    // (0 off, 2, 4, 8, 16; capped at what the card can). Sharper road and kerbs at flat angles, less
    // shimmer of their texture far away.
    int anisotropy = 0; // off by default: sharper far road showed more streaks in my test (2026-11-29)
    // Road sheen fix (0 off, 1 on): the light bands along the kerbs of curves that move with the view are the game's
    // own sky reflection on the road at grazing angles; its Fresnel lookup is held there (plugin.cpp, sheenBeforeDraw).
    int roadSheenFix = 1;
    // Game shadows (the older games, 2.1.1): false leaves the game's own shadow map out of the main camera (its coarse
    // sun shadows laid bands beside the pipes over the road; ours replace them: plugin.cpp, gameShadowBeforeDraw).
    bool legacyGameShadows = false;
    // Road highlight clamp (the older games, 2.1.1): with Game HDR the Stadium blocks' own output is cut at white as in
    // the game's 8-bit target (plugin.cpp, hdrClampBeforeDraw).
    bool legacyHdrClamp = true;
    bool msaaAlphaToCoverage = true;
    // ViewDistance: 0 as far as the game draws, 1..4 the main camera stops at 1500 / 1000 / 700 / 500 m
    // (engine::viewDistanceLimit; not in photo mode or the video export). A machine setting.
    int viewDistance = 0;
    // BlockDetail: 0 the game's block meshes, 1/2/3 the smooth mesh to 1.5x/2x/4x the distance (road blocks
    // twice that: 3x/4x/8x), 4 Max (always the
    // smooth mesh). engine::blockDetail: the game's own mesh distance scale. A machine setting.
    int blockDetail = 0;
    // GrassReach: 0 the game's detail grass (the blades around the camera), 1/2/3 to 1.5x/2x/3x its distance
    // (engine::grassReach: the grass mips' own far distances). A machine setting.
    int grassReach = 0;
    bool taaOverlayFix = true;      // TAA: overlays drawn onto the car (CenterSpeed's digits) don't smear: tight colour box and more of the current frame there
    bool taaNoFxaa = true;          // with TAA and its jitter: no FXAA / SMAA before it (TAA smooths the edges, two blurs in a row made the image soft)
    float taaSharpen = 0.5f;        // sharpening that only runs with TAA on, wider than Sharpen's cross (undoes some of the history's blur)
    bool taaRawSamples = false;     // TAA reads the jittered frame as it is instead of shifting it back with a bilinear read (crisper)
    float taaCrisp = 0.0f;          // 0..1: raises the least share of the current frame (0.04 up to 0.12): crisper, a little less calm
    bool cinematicOnlyInReplays = true; // motion blur and DOF only in replays, intros and the video export
    bool videoExportBest = true;   // the game's video export: full quality, effects on the video's clock, every supersample shaded
    int videoCodec = 1;            // the export's file: 0 the game's AVI (its codec dialog), 1 MP4 H.264, 2 MP4 HEVC, 3 MP4 AV1
    float videoBitrate = 0.0f;     // MP4: Mbit/s, 0 = constant quality (VideoQuality) instead of a bitrate
    int videoQuality = 80;         // MP4: 0..100; NVENC: its CQ (80 = 24.5), other cards: average bitrate (80 = 0.31 bit per pixel and frame), ffmpeg: CRF (80 = 20.5)
    bool video10Bit = false;       // HEVC and AV1 in 10 bits (no banding in skies and fog); H.264 stays 8 bits with dither
    int videoEncoder = 0;          // 0 the graphics card's encoder (Media Foundation), 1 a software encoder through your own ffmpeg.exe
    int videoFfmpegPreset = 1;     // ffmpeg: 0 fast, 1 balanced, 2 best (slowest)
    bool videoOwnFrames = true;    // the mod renders the video's frames: every sample summed in float, graded once a frame
    float videoShutter = 360.0f;   // the game's motion blur: degrees of the frame its sub-frames cover (180 = film)
    bool videoLensDof = true;      // depth of field from the samples themselves (the camera moves over the lens), with enough of them
    float videoGrain = 0.5f;       // the look's film grain in the video (grain costs the encoder much of its bits)
    int videoAspect = 0;           // 0 as shot, 1 2:1, 2 2.39:1 (cropped: the file holds only the picture)
    bool videoHdr = false;         // HDR10 video (PQ, BT.2020; HEVC or AV1 in 10 bits, the mod's own frames)
    float videoHdrPeak = 1000.0f;  // HDR10: the brightest light in nits (the tone curve's top, the file's metadata)
    float videoHdrWhite = 203.0f;  // HDR10: the game's white (the SDR image's 1.0) in nits; 203 is BT.2408's reference white
    // The export's sound mixed by OpenAL Soft on the video's clock while the frames render (src/oalrender.h),
    // no real-time pass afterwards. Read at the game's start (the game's sound then plays through OpenAL Soft).
    bool videoSoundRender = true;
    bool autoQuality = true;       // lower the effect quality when the frame rate drops below the target
    float targetFps = 60.0f;
    // The game's 3D image and every effect at this fraction of the screen's resolution, brought back
    // up with AMD FSR 1 before the HUD (needs GameHdr). 1 = off: the full resolution, as before.
    float renderScale = 1.0f;
    // FSR 1's sharpening (RCAS) after the upscale: 1 = AMD's strongest, 0 = none. It replaces the
    // look's Sharpen while the image is scaled (sharpened before the upscale, its halos grow).
    float fsrSharpness = 0.8f;

    // Lighting (screen-space, reconstructed from depth)
    float aoStrength = 1.0f;
    float aoRadius = 1.6f;          // metres
    float shadowStrength = 0.95f;   // screen-space sun shadows
    float shadowLength = 9.0f;      // metres
    float longShadows = 0.8f;       // world-space height map shadows (long, off-screen casters)
    float longShadowRange = 120.0f; // metres
    int longShadowQuality = 1;      // 0: traced in 24 steps (as before 2026-10-16), 1: every map cell along the ray (light grid)
    int shadowFilter = 1;           // 0 Old: the sun shadows as in 1.6; 1 New: stable long shadows, grass as ground, strength before the blur
    float neonLight = 0.6f;         // coloured light sources light up their surroundings
    float sunLight = 0.6f;          // directional sun relighting (N.L)
    float ambientTint = 0.55f;      // sky-coloured fill in shadow
    float sunColor[3] = {1.00f, 0.86f, 0.66f};
    float gameSunColor = 0.7f;      // how much of the game's own light colour (time of day) to use
    float skyColor[3] = {0.55f, 0.72f, 1.00f};
    float sunElevationOverride = -1.0f; // degrees; < 0 uses the game's light
    float sunAzimuthOverride = 0.0f;    // degrees; < 0 keeps the game's light's compass direction (2.1.1)
    // 2.1.1, no menu setting (only presets set it: Golden Hour 7): our clear sky (SkyMode 1) is coloured as for a
    // sun this many degrees lower than the one that lights the scene (not below 8 degrees); the haze, the ambient
    // light and the reflections keep the real sun's sky.
    float skyColorDrop = 0.0f;

    // Sky & atmosphere
    int skyMode = 0;               // 0 game, 1 clear sky, 2 starry night, 3 black hole, 4 aurora, 5 ring world
    float skyNight = -1.0f;        // scene darkening for night skies (< 0 = automatic)
    float nightDepth = 0.25f;      // 2.0: how deep the automatic night darkening goes (0.25 = as up to 1.7: 0.35 on night maps, 0.95 on day maps; 1 = real night)
    float skyRotation = 0.0f;      // degrees: rotates galaxy / black hole / aurora
    float skyBrightness = 1.0f;
    float cloudAmount = 0.5f;
    float starAmount = 1.0f;
    float auroraSpeed = 1.0f;      // how fast the aurora curtains move
    float skyEffectSize = 1.0f;    // black hole size (above ~3 the camera is right at its disk, 0 = none)
    float blackHoleAzimuth = 0.0f;    // degrees, turns with the sky; the black hole lights the scene
    float blackHoleElevation = 15.6f; // degrees
    float planetSize = 0.0f;       // ringed planet in the space skies (0 = none)
    int planetType = 0;            // ring world: 0 Saturn, 1 Jupiter, 2 ice giant, 3 exotic
    int planetView = 1;            // ring world: 0 distant, 1 next to the rings, 2 on the rings
    float planetAzimuth = 35.0f;   // degrees
    float planetElevation = 14.0f; // degrees
    float volumetricClouds = 0.0f; // ray-marched cloud layer (0 = off)
    float cloudCoverage = 0.45f;
    float cloudHeight = 1600.0f;   // metres above the stadium floor
    float skyEnhance = 0.6f;
    float sunGlow = 0.9f;
    float fogDensity = 0.35f;
    float fogHeightFalloff = 0.6f;
    float fogSunScatter = 0.7f;
    float hazeDistance = 1.0f;      // < 1: the haze closes in nearer the camera (less visibility)

    // Volumetric light shafts
    float godRays = 1.5f;
    float globalIllumination = 0.5f; // one bounce of coloured light (screen space)
    float volumetricLight = 0.6f;  // sun shafts with shadows in the haze (needs the height map)
    float godRayDecay = 0.99f;

    // Bloom & lens
    float bloom = 0.09f;
    float bloomRadius = 0.85f;
    float highlightBoost = 3.5f;   // LDR -> HDR expansion of light sources
    float borderGlow = 1.0f;       // EngineLights: the neon strips' (road borders') glow, 1 = as the guess let them glow
    float lampGlare = 0.7f;        // EngineLights: this part of the lamps' light leaves their core and spreads wide and soft around them (0 = off)
    float lampHaze = 1.0f;         // EngineLights: the light the haze takes from the lamps glows in the air around them (1 = all of it, 0 = off)
    bool lampSkyHalos = false;     // EngineLights at night: the lamps' halos also over the sky, not cut at the edge of what the lamp sits on
    float floodlights = 1.0f;      // EngineLights: the strength of floodlights and lamps (the game's glows) and the light they spill, apart from the neon borders and HighlightBoost (1 = as before)
    float carHeadlights = 0.0f;    // two spotlights from the front of the car the camera follows, lighting the road, the walls and the haze (0 = off, 1 = full; needs the engine's car)
    float carHeadlightRange = 90.0f; // CarHeadlights: how far the light reaches (m)
    float carHeadlightBeam = 0.5f;   // CarHeadlights: how strongly the cone shows in the air (0 = only the light on surfaces)
    float lensFlare = 0.25f;
    float chromaticAberration = 0.05f;
    float vignette = 0.25f;
    float filmGrain = 0.012f;

    // Exposure & tonemapping
    float exposure = 0.0f;         // EV
    float autoExposure = 0.5f;
    float contrast = 1.06f;
    float toneKnee = 0.5f;         // tone curve: linear up to here, then the soft shoulder (higher = brighter highlights)
    int toneCurve = 1;             // ManiaPlanet: 0 the engine's curve, 1 the mod's (above), 2 ACES
    float nightSurfaces = 0.8f;    // night maps: floodlit surfaces kept at this part of the game's white (lamps always in full)
    float saturation = 1.08f;
    float vibrance = 0.25f;
    float temperature = 0.08f;
    float tint = 0.0f;
    float lift = 0.0f;
    float gamma = 1.0f;
    float gain = 1.0f;
    float shadowTint = 0.25f;      // split toning: cool shadows / warm highlights

    // Weather & surfaces
    float wetness = 0.0f;          // wet roads: darker, glossy, reflective
    float rain = 0.0f;             // falling rain and ripples
    float spray = 0.0f;            // water thrown up behind the car on wet roads (off by default)
    float snow = 0.0f;             // falling snow (2 = blizzard)
    float snowCover = 0.0f;        // snow lying on the ground, the grass and everything facing up
    float puddles = 0.0f;          // standing water on flat ground
    float waterSurfaces = 1.0f;   // waves, reflections and refraction on the game's water (pools, sea)
    float waterSplash = 0.6f;      // the car's splash, wake and drips where it enters, drives through and leaves the game's water (pools, sea)
    // The water's look with Water clarity (water10): 0 Game (the game's water with our waves and
    // reflections, as up to 1.4), 1 Clear (clear water, the physical Fresnel: water9), 2 Reflective
    // (the water mirrors almost always, the clear water only looking nearly straight down; the sky
    // continued past the screen's top where nothing else is mirrored).
    // 3 Calm (water11, the default): the game's own water (its planar mirror, no holes or edges,
    // darker looking down), only its normal map calmed (WaterCalm); none of our water passes.
    int waterLook = 3;
    float waterCalm = 0.7f;        // Calm: how much the game's water normal map is softened (0 = its ripples, 1 = 4 mip levels softer)
    float waterClarity = 0.5f;     // the game's water clear: the bottom shows through, depth tints it, foam at the edges (0 = the game's own murk)
    float lightning = 0.0f;        // lightning flashes (how often)
    bool lensDrops = false;        // rain drops on the lens (only while it rains)
    bool weatherShelter = true;    // no rain or snow under roofs, bridges and in buildings
    float weatherSound = 0.45f;    // volume of rain and thunder (only plays with rain or lightning)
    float reflections = 0.0f;      // dry glossy reflections on the track
    float reflectionBlur = 0.35f;  // 0 = a mirror, 1 = a soft sheen (dry track)
    float grassDetail = 0.0f;      // grass blades and patches
    float mowingStripes = 0.5f;    // stadium mowing pattern
    float wind = 0.5f;

    // Cinematic (replays, video export)
    float motionBlur = 0.0f;       // fraction of the frame-to-frame camera motion
    float depthOfField = 0.0f;
    float focusDistance = 0.0f;    // metres, 0 = auto focus
    int dofAutofocus = 0;          // the auto focus sits on 0 the middle of the screen, 1 the player's car (where the engine draws it)
    float bokehSize = 12.0f;       // max blur radius in pixels at 1080p

    // Anti-aliasing & sharpening
    bool fxaa = true;
    bool smaa = true;              // with fxaa: SMAA 1x does the edge smoothing instead of FXAA
    bool taa = false;              // temporal anti-aliasing / stabilisation (smooths the long shadows' steps; off by default since 2.0: it smears moving things)
    float sharpen = 0.8f;
    // Not a field (no menu row, no ini key): AO and shadows averaged over frames without TAA (PS_AOTemporal),
    // the previewer's --noaotemporal turns it off for a comparison.
    bool aoTemporal = true;
};

// The anti-aliasing choice as the switches the pipeline reads (they stay in the ini for old files; the
// menu shows only the choice). Applied to the copy the frame renders with. On is MSAA where the game's
// image could be drawn multisampled (plugin.cpp turns SMAA off for that camera), else SMAA: TAA with
// jitter made the car shake behind CenterSpeed's digits and far cables flicker in my test, so the menu
// offers no TAA any more (VR keeps its own switch, VrTaa, see the plugin).
inline void applyAntiAliasing(Settings& s) {
    s.taa = false;
    s.taaJitter = false;
    s.taaRawSamples = false;
    s.taaNoFxaa = true;
    s.taaOverlayFix = true;
    s.taaSharpen = 0.5f;
    s.taaCrisp = 0.0f;
    s.fxaa = s.antiAliasing >= 1;
    s.smaa = true;
}

} // namespace tmshaders
