"""Writes opentmf/tmvs-look/plugin.json: the OpenTMF shader pack of the TMVS look (docs/PLUGIN-API.md 8 and 11 of
OpenTMF, plugin.schema.json). Params carry the TMVS keys, labels, groups and ranges of src/config.cpp's field
table (read from tools/opentmf/fields.csv, written by make_looks.py from tmvs_presetdump), defaults are Vibrant
at Medium (the default of a new installation).

    python tools/opentmf/make_manifest.py
"""
import csv
import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
PACK = os.path.join(ROOT, "opentmf", "tmvs-look")

# The pack's params in the order of struct Params (colours first: vec4 alignment without holes).
# (key, kind, host binding or None, extra)
PARAMS = [
    ("SunColor", "color", None),
    ("SkyColor", "color", None),
    ("Exposure", "float", None),
    ("AutoExposure", "float", None),
    ("Contrast", "float", None),
    ("Saturation", "float", None),
    ("Vibrance", "float", None),
    ("Temperature", "float", None),
    ("Tint", "float", None),
    ("Lift", "float", None),
    ("Gamma", "float", None),
    ("Gain", "float", None),
    ("SplitToning", "float", None),
    ("ToneKnee", "float", None),
    ("GameSunColor", "float", None),
    ("Bloom", "float", None),
    ("BloomRadius", "float", None),
    ("BorderGlow", "float", None),
    ("LensFlare", "float", None),
    ("ChromaticAberration", "float", None),
    ("Vignette", "float", None),
    ("FilmGrain", "float", None),
    ("DepthOfField", "float", None),
    ("FocusDistance", "float", None),
    ("BokehSize", "float", None),
    ("CinematicOnlyInReplays", "bool", None),
    ("Sharpen", "float", None),
    # Edge smoothing (TMVS Image quality, config.cpp:153, 164-165): passes fxaa, smaa-edges, smaa-weights, smaa-blend.
    ("AntiAliasing", "int", None),
    ("FXAA", "bool", None),
    ("SMAA", "bool", None),
    ("GodRays", "float", "improved.shafts"),
    ("GodRayDecay", "float", "improved.shaft_decay"),
    ("AOStrength", "float", "improved.ao"),
    ("GameHdr", "bool", None),
    # TMVS' Video grain: the film grain in a video (plugin.cpp:6294), read by display.wgsl alone.
    ("VideoGrain", "float", None),
]

# The TMVS settings the host renders itself: `tmvs.<Key>` (OpenTMF docs/PLUGIN-API.md 8.6 and crates/tmf-shaderpack/src/tmvs.rs
# at dafcecd, 82 keys; SkyColorDrop is new there, a preset field without an ini key, tools/presetdump.cpp prints it). A pack param with "host": "tmvs.<Key>" drives the host's TMVS world passes; they run only when at
# least one such param exists. Every key is bound (BorderGlow too: while the chain runs the host's improved.glow does nothing); the ones that the screen passes already use (SunColor, SkyColor,
# GameSunColor, GameHdr, CinematicOnlyInReplays) keep their place in PARAMS, the others are appended in the host's order.
HOST_KEYS = [
    "ShadowStrength", "LongShadows", "NeonLight", "GlobalIllumination", "SunLight", "AmbientTint", "ShadowLength",
    "LongShadowRange", "LongShadowQuality", "ShadowFilter", "AORadius", "SunColor", "GameSunColor", "SkyColor",
    "SunElevation", "SunAzimuth", "CasterShadows", "SkyMode", "SkyEnhance", "SkyBrightness", "SkyNight", "NightDepth",
    "SkyRotation", "SunGlow", "CloudAmount", "StarAmount", "AuroraSpeed", "SkyEffectSize", "BlackHoleAzimuth",
    "BlackHoleElevation", "PlanetType", "PlanetSize", "PlanetView", "PlanetAzimuth", "PlanetElevation",
    "VolumetricClouds", "CloudCoverage", "CloudHeight", "FogDensity", "HazeDistance", "FogHeightFalloff",
    "FogSunScatter", "VolumetricLight", "HighlightBoost", "BorderGlow", "Floodlights", "LampGlare", "LampHaze", "LampSkyHalos", "GameHdr", "GameMaterials", "Rain", "Snow", "Wetness", "Puddles", "SnowCover",
    "Lightning", "Wind", "LensDrops", "WeatherShelter", "Spray", "WeatherSound", "Reflections", "ReflectionBlur",
    "WaterSurfaces", "WaterClarity", "WaterLook", "WaterCalm", "WaterSplash", "CleanWater", "SharpWaterMirror",
    "GrassDetail", "MowingStripes", "MotionBlur", "CinematicOnlyInReplays", "TAA", "TAAJitter", "TAASharpen", "TAACrisp",
    "TAARawSamples", "Quality", "SkyColorDrop", "RoadSheenFix", "TextureFiltering",
] + [
    # ViewDistance and WaterFarReflections: OpenTMF has them. NightSurfaces is not bound: OpenTMF keeps EngineLights on,
    # and TMVS uses NightSurfaces only without it (src/pipeline.cpp:4327).
    "ViewDistance", "WaterFarReflections",
] + [
    # Ghost*, DofAutofocus and CarHeadlight*: OpenTMF 97c8c9f has them. The rest is bound before the host has it (the
    # loader logs "host effect unknown, only the uniform is set" for each); the menu shows those as "Waits for OpenTMF":
    # kWaiting in opentmf/native/src/menu_pages.cpp.
    "GhostTint", "GhostColor", "GhostVisibility", "DofAutofocus", "FocusDistance", "CarHeadlights", "CarHeadlightRange", "CarHeadlightBeam",
    "NeonTrail", "TrailColor", "TrailWidth", "TrailTyres", "TrailDuration", "TrailKeepRuns", "CasterAlphaTest",
    "GameSkyClouds", "OverlapFix", "MSAASamples", "RenderScale", "FsrSharpness", "GameNight", "EngineMoon", "EvenBlockLight", "RealisticClouds",
]
# The video export (config.cpp:136-151): OpenTMF starts its exporter with them. VideoExportBest: OpenTMF raises
# Quality to 2 in the export's values only. Not bound: VideoSoundRender (always so in OpenTMF), and VideoLensDof, VideoHdr,
# VideoHdrPeak, VideoHdrWhite (not in OpenTMF).
VIDEO_HOST_KEYS = ["VideoCodec", "VideoQuality", "Video10Bit", "VideoBitrate", "VideoEncoder", "VideoFfmpegPreset", "VideoOwnFrames",
                   "VideoShutter", "VideoAspect", "VideoExportBest"]
HOST_KEYS += VIDEO_HOST_KEYS
LABELS = {"VideoOwnFrames": "Blend samples"}  # TMVS: "Blend samples in HDR"; OpenTMF blends finished 8-bit pictures
# Host keys that are installation settings in TMVS (config.cpp isSystemField): never part of a look.
SYSTEM_HOST_KEYS = ["ViewDistance", "WaterFarReflections", "GhostTint", "GhostColor", "GhostVisibility", "NeonTrail", "TrailColor",
                    "TrailWidth", "TrailTyres", "TrailDuration", "TrailKeepRuns", "CasterAlphaTest", "GameSkyClouds",
                    "OverlapFix", "MSAASamples", "RenderScale", "FsrSharpness", "GameNight", "EngineMoon", "EvenBlockLight", "RealisticClouds"] + VIDEO_HOST_KEYS
# Host keys that are no TMVS setting: Effects on/off (F7, settings.enabled) and Studio's Debug view (settings.debugView).
EXTRA_HOST_PARAMS = [
    {"name": "Enabled", "type": "bool", "default": True, "group": "Game integration", "label": "Effects",
     "host": "tmvs.Enabled",
     "description": "Effects on/off (F7 in TMVS, settings.enabled). OpenTMF e6251b1: 0 stops the host's TMVS parts, absent counts as 1; the native part switches the pack's passes itself. Not part of the looks."},
    {"name": "DebugView", "type": "int", "default": 0, "min": 0, "max": 8, "group": "Game integration", "label": "Debug view",
     "host": "tmvs.DebugView",
     "description": "Studio's Debug view (src/menu.cpp:55 kDebugViews, 0 = final image). Not part of the looks."},
] + [
    # Photo mode (OpenTMF 97c8c9f runs it, F6): settings.ini [General] in TMVS (config.h:139-145), so not part of the looks.
    # SplitPhotoLabels and MapFileNames: names in and of the photos.
    {"name": n, "type": t, "default": d, **({"min": lo, "max": hi} if t != "bool" else {}), "group": "Photo mode", "label": l,
     "host": "tmvs." + n, "description": "Photo mode (src/config.h:139). Not part of the looks."}
    for n, t, d, lo, hi, l in (
        ("PhotoAuto", "bool", False, 0, 1, "Auto photo mode"), ("PhotoHideHud", "bool", True, 0, 1, "Hide HUD"),
        ("PhotoHideCar", "bool", False, 0, 1, "Hide car"), ("PhotoTiles", "int", 2, 2, 4, "Hi-res photo"),
        ("PhotoDof", "float", 0.5, 0.0, 1.0, "Aperture"), ("SplitPhotoLabels", "bool", True, 0, 1, "Photo labels"),
        ("MapFileNames", "bool", True, 0, 1, "Map names"))
]
SCREEN_KEYS = {k for k, _, _ in PARAMS}
WORLD_KEYS = [k for k in HOST_KEYS if k not in SCREEN_KEYS]

# Studio's group names (docs/settings.md).
GROUPS = {"Colour": "Colour", "Bloom and lens": "Bloom and lens", "Cinematic": "Cinematic", "Image quality": "Image quality",
          "Haze and light shafts": "Haze and light shafts", "Lighting": "Lighting", "Game integration": "Game integration"}


def main():
    fields = {}
    with open(os.path.join(HERE, "fields.csv"), newline="") as f:
        for row in csv.DictReader(f):
            fields[row["key"]] = row
    defaults = {}
    with open(os.path.join(HERE, "presets.csv"), newline="") as f:
        for row in csv.DictReader(f):
            if row["preset"] == "Vibrant" and row["level"] == "1":
                defaults[row["key"]] = row["value"]
    params = []
    world = [(k, {"float": "float", "int": "int", "bool": "bool", "color": "color"}[fields[k]["kind"]], None) for k in WORLD_KEYS]
    for key, kind, host in PARAMS + world:
        if key in HOST_KEYS:
            host = "tmvs." + key
        fd = fields[key]
        p = {"name": key, "type": kind, "label": LABELS.get(key, fd["label"]), "group": GROUPS.get(fd["category"], fd["category"])}
        v = defaults[key]
        if kind == "color":
            p["default"] = [round(float(x), 4) for x in v.split(";")] + [1.0]
        elif kind == "bool":
            p["default"] = v == "1"
        elif kind == "int":
            p["default"] = int(float(v))
            p["min"] = int(float(fd["min"]))
            p["max"] = int(float(fd["max"]))
        else:
            p["default"] = round(float(v), 4)
            p["min"] = float(fd["min"])
            p["max"] = float(fd["max"])
        if host:
            p["host"] = host
        if key == "GameHdr":
            p["description"] = "Bound to the host's TMVS passes (tmvs.GameHdr): the host draws the game's float image with it. The tone shoulder is 3.0 wide with it, else 1.7 (shaders/tmvs.hlsl:4708, src/pipeline.cpp:3292)."
        if key in ("FXAA", "SMAA"):
            p["description"] = "TMVS' switch behind AntiAliasing (in the game applyAntiAliasing sets FXAA = AntiAliasing and SMAA on, settings.h:262-276); kept to choose FXAA. Not part of the looks."
        if key in ("TAA", "TAAJitter", "TAASharpen", "TAACrisp", "TAARawSamples"):
            p["description"] = "Host TAA step (tmvs.TAA ...). In TMVS 2.2 the game keeps TAA off (applyAntiAliasing, settings.h:267-273); TAAJitter, TAASharpen, TAACrisp, TAARawSamples are installation settings (config.cpp isSystemField). Not part of the looks."
        if key == "ViewDistance":
            p["description"] = "Host switch (tmvs.ViewDistance, OpenTMF e6251b1): Full, 1500, 1000, 700, 500 m. An installation setting in TMVS (config.cpp isSystemField), so not part of the looks."
        elif key in SYSTEM_HOST_KEYS:
            p["description"] = "Host setting (tmvs.%s). An installation setting in TMVS (config.cpp isSystemField), so not part of the looks." % key
        if key == "VideoGrain":
            p["description"] = "The film grain in a video, times FilmGrain (src/plugin.cpp:6294). An installation setting in TMVS (config.cpp isSystemField), so not part of the looks."
        if key == "MSAASamples":
            # The menu offers 2, 4 and 8; 0 is AntiAliasing off (plugin.cpp:1962-1963: no MSAA then), which the host cannot see.
            p["min"] = 0
            p["description"] += " 0: anti-aliasing is off."
        if key in ("RoadSheenFix", "TextureFiltering"):
            p["description"] = "Host engine switch (tmvs.%s, OpenTMF 9debca8). An installation setting in TMVS (config.cpp isSystemField, kept by applyPreset), so not part of the looks." % key
        if key == "AntiAliasing":
            p["description"] = "Edge smoothing after the colour look (TMVS: SMAA, or FXAA with SMAA off). TMVS skips it where MSAA drew the edges (src/plugin.cpp:6213); the pack cannot see the host's MSAA. Not part of the looks (an installation setting in TMVS)."
        params.append(p)
    params += EXTRA_HOST_PARAMS
    params.append({"name": "Lut", "type": "lut", "default": -1, "group": "Colour", "label": "Colour look (LUT)",
                   "description": "-1 = none. Not part of presets (settings.ini [General] Lut in TMVS)."})
    params.append({"name": "LutAmount", "type": "float", "default": 1.0, "min": 0.0, "max": 1.0, "group": "Colour", "label": "Amount"})

    half, levels = 0.5, []
    targets = [
        {"name": "dof_a", "format": "rgba16float", "scale": 0.5},
        {"name": "dof_b", "format": "rgba16float", "scale": 0.5},
        {"name": "cine", "format": "rgba16float", "scale": 1.0},
        {"name": "dof_full", "format": "rgba16float", "scale": 1.0},
    ]
    for i in range(1, 7):
        targets.append({"name": "bd%d" % i, "format": "rgba16float", "scale": 0.5 ** i})
    for i in range(1, 6):
        targets.append({"name": "bu%d" % i, "format": "rgba16float", "scale": 0.5 ** i})
    # The one value a pack keeps between frames is a persistent 1x1 r32float (spec 8.3, tmvs-needs H5): the eased
    # exposure. A pass cannot read and write one target, so it is computed into a small plain target and copied
    # (store.wgsl). The eased focus is the host's (input `focus`, OpenTMF 4f20ce6), so no target may have that name.
    targets.append({"name": "adapt_next", "format": "r32float", "scale": 0.015625})
    targets.append({"name": "adapted", "format": "r32float", "scale": 1.0, "persistent": True})
    # The display-referred image and the edge smoothing's targets: A8R8G8B8 in TMVS (src/pipeline.cpp:299-300, 1281).
    for name in ("display", "aa", "smaa_edges", "smaa_weights", "aa_out"):
        targets.append({"name": name, "format": "rgba8unorm", "scale": 1.0})
    # The host's TAA step writes here: TMVS' m_taa is A16B16G16R16F (src/pipeline.cpp:4345-4346), its input m_ldr2 8 bit.
    targets.append({"name": "taa_out", "format": "rgba16float", "scale": 1.0})

    # Passes the host skips (OpenTMF PLUGIN-API 8.7, a7d9d64) where they would only copy, on TMVS' own conditions.
    # Edge smoothing: edge_aa() in passes/fxaa.wgsl and smaa_*.wgsl (src/pipeline.cpp:4350-4351, MSAA and video samples
    # as frame.mode.y/z); its TAA-with-jitter case needs an AND and stays in the shaders. Depth of field: pipeline.cpp:4099
    # (dof = DepthOfField > 0); the CinematicOnlyInReplays case needs frame.mode.x and stays in dof.wgsl's dof_on().
    AA_OFF = ["frame.mode.y>1", "frame.mode.z>1", "param:AntiAliasing==0", "param:FXAA==0"]
    DOF_OFF = ["param:DepthOfField<=0"]
    # Photo mode's full-resolution blur (src/pipeline.cpp:4111-4141) costs nothing elsewhere: skipped, `scene` stands in.
    NO_PHOTO = DOF_OFF + ["frame.mode.w==0"]
    passes = [
        {"name": "dof-blur", "skip_if": DOF_OFF, "shader": "passes/dof.wgsl", "entry": "fs_blur", "inputs": ["scene", "scene", "depth", "focus", "scene"], "output": "dof_a", "slot": "hdr"},
        {"name": "dof-smooth", "skip_if": DOF_OFF, "shader": "passes/dof.wgsl", "entry": "fs_smooth", "inputs": ["dof_a", "dof_a", "depth", "focus", "dof_a"], "output": "dof_b", "slot": "hdr"},
        {"name": "dof-photo-blur", "skip_if": NO_PHOTO, "skip_forward": "scene", "shader": "passes/dof.wgsl", "entry": "fs_photo_blur", "inputs": ["scene", "scene", "depth", "focus", "scene"], "output": "cine", "slot": "hdr"},
        {"name": "dof-photo-smooth", "skip_if": NO_PHOTO, "skip_forward": "scene", "shader": "passes/dof.wgsl", "entry": "fs_photo_smooth", "inputs": ["cine", "scene", "depth", "focus", "scene"], "output": "dof_full", "slot": "hdr"},
        {"name": "dof-composite", "skip_if": DOF_OFF, "skip_forward": "scene", "shader": "passes/dof.wgsl", "inputs": ["scene", "dof_b", "depth", "focus", "dof_full"], "output": "cine", "slot": "hdr"},
        {"name": "bloom-down-1", "shader": "passes/bloom.wgsl", "entry": "fs_down_first", "inputs": ["cine", "cine"], "output": "bd1", "slot": "hdr"},
    ]
    for i in range(2, 7):
        passes.append({"name": "bloom-down-%d" % i, "shader": "passes/bloom.wgsl", "entry": "fs_down", "inputs": ["bd%d" % (i - 1), "bd%d" % (i - 1)],
                       "output": "bd%d" % i, "slot": "hdr"})
    for i in range(5, 0, -1):
        lower = "bd6" if i == 5 else "bu%d" % (i + 1)
        passes.append({"name": "bloom-up-%d" % i, "shader": "passes/bloom.wgsl", "entry": "fs_up", "inputs": [lower, "bd%d" % i],
                       "output": "bu%d" % i, "slot": "hdr"})
    passes += [
        {"name": "exposure-meter", "shader": "passes/meter.wgsl", "inputs": ["bd4", "adapted"], "output": "adapt_next", "slot": "hdr"},
        {"name": "exposure-store", "shader": "passes/store.wgsl", "inputs": ["adapt_next"], "output": "adapted", "slot": "hdr"},
        {"name": "final", "shader": "passes/final.wgsl", "inputs": ["cine", "bu1", "bd3", "depth", "adapted", "lamps"], "output": "scene", "slot": "hdr"},
        {"name": "display", "shader": "passes/display.wgsl", "inputs": ["scene", "lut:@Lut"], "output": "display", "slot": "after-scene"},
        # TMVS' chain Final -> [FXAA | SMAA] -> Sharpen (src/pipeline.cpp:4356); each pass copies when its edge smoothing is off.
        {"name": "fxaa", "skip_if": AA_OFF + ["param:SMAA!=0"], "shader": "passes/fxaa.wgsl", "inputs": ["display"], "output": "aa", "slot": "after-scene"},
        {"name": "smaa-edges", "skip_if": AA_OFF + ["param:SMAA==0"], "shader": "passes/smaa_edges.wgsl", "inputs": ["display"], "output": "smaa_edges", "slot": "after-scene"},
        {"name": "smaa-weights", "skip_if": AA_OFF + ["param:SMAA==0"], "shader": "passes/smaa_weights.wgsl", "inputs": ["smaa_edges", "texture:smaa_area", "texture:smaa_search"],
         "output": "smaa_weights", "slot": "after-scene"},
        {"name": "smaa-blend", "skip_if": AA_OFF + ["param:SMAA==0"], "skip_forward": "aa", "shader": "passes/smaa_blend.wgsl", "inputs": ["aa", "smaa_weights"], "output": "aa_out", "slot": "after-scene"},
        # The host's TMVS TAA (OpenTMF PLUGIN-API 8.6 at 5ea3caf), where TMVS runs it: after the edge smoothing, before the
        # sharpening (src/pipeline.cpp:4356, 4412-4438). With tmvs.TAA off the host lets sharpen read aa_out as taa_out.
        {"host": "taa", "input": "aa_out", "output": "taa_out", "slot": "after-scene"},
        {"name": "sharpen", "shader": "passes/sharpen.wgsl", "inputs": ["taa_out", "depth"], "output": "scene", "slot": "after-scene"},
    ]

    manifest = {
        "_note": "Generated by tools/opentmf/make_manifest.py; the looks by make_looks.py. Template, not published. "
                 "Host requirements beyond ABI v1 draft rev. 2: C:/Coding/_build/opentmf-handoff/tmvs-needs.md.",
        "id": "tmvs-look",
        "name": "TM Vibrant Shaders: Look",
        "version": "2.3.1",
        "kind": "shader",
        "abi": 1,
        "min_host": "0.4.0",
        "games": ["opentmf"],
        "online": "online-ok",
        "description": "The TMVS colour grade, tone curve, bloom, lens effects, depth of field and sharpening, with the TMVS presets at every Intensity level.",
        "author": "cheatoskar",
        "license": "MIT",
        "homepage": "https://github.com/cheatoskar/TM-Vibrant-Shaders",
        "enabled_by_default": False,
        "permissions": ["shader"],
        "shader": {
            "slot": "hdr",
            "order": 100,
            "needs": ["depth"],
            "targets": targets,
            "luts": [{"name": "neutral", "file": "luts/neutral.cube"}],
            # SMAA's look-up textures (tools/opentmf/make_smaa_textures.py from src/smaa/*.h; MIT, THIRD_PARTY_NOTICES.md).
            "textures": [
                {"name": "smaa_area", "file": "textures/smaa_area.png", "srgb": False},
                {"name": "smaa_search", "file": "textures/smaa_search.png", "srgb": False, "filter": "nearest"},
            ],
            "passes": passes,
            "params": params,
            "looks": {
                "folder": "looks",
                "default": "vibrant",
                "per_mood": {"Day": "vibrant", "Sunrise": "golden-hour", "Sunset": "golden-hour", "Night": "night"},
                "levels": ["low", "medium", "high", "extreme"],
                "user_folder": True,
            },
        },
    }
    with open(os.path.join(PACK, "plugin.json"), "w", newline="\n") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")
    print("plugin.json: %d params, %d passes, %d targets" % (len(params), len(passes), len(targets)))


if __name__ == "__main__":
    main()
