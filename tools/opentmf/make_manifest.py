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
    ("GodRays", "float", "improved.shafts"),
    ("GodRayDecay", "float", "improved.shaft_decay"),
    ("AOStrength", "float", "improved.ao"),
    ("GameHdr", "bool", None),
]

# The TMVS settings the host renders itself: `tmvs.<Key>` (OpenTMF docs/PLUGIN-API.md 8.6 and crates/tmf-shaderpack/src/tmvs.rs
# at 520e164, 81 keys). A pack param with "host": "tmvs.<Key>" drives the host's TMVS world passes; they run only when at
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
    "TAARawSamples", "Quality",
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
        p = {"name": key, "type": kind, "label": fd["label"], "group": GROUPS.get(fd["category"], fd["category"])}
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
            p["description"] = "Bound to the host's TMVS passes (tmvs.GameHdr). The pack's own tone shoulder does not use it: TMVS takes the wide shoulder only from the game's float image (shaders/tmvs.hlsl:4701)."
        params.append(p)
    params.append({"name": "Lut", "type": "lut", "default": -1, "group": "Colour", "label": "Colour look (LUT)",
                   "description": "-1 = none. Not part of presets (settings.ini [General] Lut in TMVS)."})
    params.append({"name": "LutAmount", "type": "float", "default": 1.0, "min": 0.0, "max": 1.0, "group": "Colour", "label": "Amount"})

    half, levels = 0.5, []
    targets = [
        {"name": "dof_a", "format": "rgba16float", "scale": 0.5},
        {"name": "dof_b", "format": "rgba16float", "scale": 0.5},
        {"name": "cine", "format": "rgba16float", "scale": 1.0},
    ]
    for i in range(1, 7):
        targets.append({"name": "bd%d" % i, "format": "rgba16float", "scale": 0.5 ** i})
    for i in range(1, 6):
        targets.append({"name": "bu%d" % i, "format": "rgba16float", "scale": 0.5 ** i})
    # The one value a pack keeps between frames is a persistent 1x1 r32float (spec 8.3, tmvs-needs H5): the eased auto
    # focus and the eased exposure. A pass cannot read and write one target, so each is computed into a small plain
    # target and copied (store.wgsl).
    targets.append({"name": "focus_next", "format": "r32float", "scale": 0.015625})
    targets.append({"name": "focus", "format": "r32float", "scale": 1.0, "persistent": True})
    targets.append({"name": "adapt_next", "format": "r32float", "scale": 0.015625})
    targets.append({"name": "adapted", "format": "r32float", "scale": 1.0, "persistent": True})
    targets.append({"name": "display", "format": "rgba16float", "scale": 1.0})

    passes = [
        {"name": "dof-focus", "shader": "passes/dof.wgsl", "entry": "fs_focus", "inputs": ["scene", "scene", "depth", "focus"], "output": "focus_next", "slot": "hdr"},
        {"name": "dof-focus-store", "shader": "passes/store.wgsl", "inputs": ["focus_next"], "output": "focus", "slot": "hdr"},
        {"name": "dof-blur", "shader": "passes/dof.wgsl", "entry": "fs_blur", "inputs": ["scene", "scene", "depth", "focus"], "output": "dof_a", "slot": "hdr"},
        {"name": "dof-smooth", "shader": "passes/dof.wgsl", "entry": "fs_smooth", "inputs": ["dof_a", "dof_a", "depth", "focus"], "output": "dof_b", "slot": "hdr"},
        {"name": "dof-composite", "shader": "passes/dof.wgsl", "inputs": ["scene", "dof_b", "depth", "focus"], "output": "cine", "slot": "hdr"},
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
        {"name": "sharpen", "shader": "passes/sharpen.wgsl", "inputs": ["display", "depth"], "output": "scene", "slot": "after-scene"},
    ]

    manifest = {
        "_note": "Generated by tools/opentmf/make_manifest.py; the looks by make_looks.py. Template, not published. "
                 "Host requirements beyond ABI v1 draft rev. 2: C:/Coding/_build/opentmf-handoff/tmvs-needs.md.",
        "id": "tmvs-look",
        "name": "TM Vibrant Shaders: Look",
        "version": "2.3.0",
        "kind": "shader",
        "abi": 1,
        "min_host": "0.6.0",
        "games": ["opentmf"],
        "online": "online-ok",
        "description": "The TMVS colour grade, tone curve, bloom, lens effects, depth of field and sharpening, with the TMVS presets at every Intensity level.",
        "author": "The TM Horizon authors",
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
