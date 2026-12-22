"""Writes the OpenTMF pack's looks (opentmf/tmvs-look/looks/*.ini) from the mod's own preset code.

    python tools/opentmf/make_looks.py <tmvs_presetdump.exe>

Writes plugin.json too (make_manifest.py, its defaults are Vibrant at Medium). Runs tmvs_presetdump (tools/presetdump.cpp: applyPreset + applyIntensity for every built-in preset and level),
keeps its output in tools/opentmf/presets.csv and fields.csv, and writes per preset five looks in TMVS' preset
format (section [Preset], [Info] Description=): <slug>.ini at Medium (the default of a new installation) and
<slug>-low/-medium/-high/-extreme.ini. Only the keys the pack has as params are written (the host logs every
unknown key); the rest of a preset (lighting, sky, weather) needs host functions (tmvs-needs.md).
"""
import csv
import io
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
PACK = os.path.join(ROOT, "opentmf", "tmvs-look")
LEVELS = ["low", "medium", "high", "extreme"]

# src/menu.cpp kBuiltIn: the line under each preset card.
BLURBS = {}


def blurbs():
    text = open(os.path.join(ROOT, "src", "menu.cpp"), encoding="utf-8").read()
    for name, blurb in re.findall(r'\{"([^"]+)", "([^"]+)", \d\}', text):
        BLURBS[name] = blurb


def slug(name):
    return re.sub(r"[^a-z0-9]+", "-", name.lower()).strip("-")


def fmt(value, kind):
    if kind == "color":
        return ",".join("%.3f" % float(x) for x in value.split(";"))
    if kind in ("bool", "int"):
        return value
    v = float(value)
    s = ("%.4f" % v).rstrip("0").rstrip(".")
    return s if s not in ("-0", "") else "0"


def main():
    exe = sys.argv[1]
    presets_csv = subprocess.run([exe], capture_output=True, text=True, check=True).stdout
    fields_csv = subprocess.run([exe, "--fields"], capture_output=True, text=True, check=True).stdout
    for name, text in (("presets.csv", presets_csv), ("fields.csv", fields_csv)):
        with open(os.path.join(HERE, name), "w", newline="\n") as f:
            f.write(text.replace("\r\n", "\n"))
    blurbs()
    sys.path.insert(0, HERE)
    import make_manifest
    make_manifest.main()
    manifest = json.load(open(os.path.join(PACK, "plugin.json")))
    kinds = {p["name"]: p["type"] for p in manifest["shader"]["params"]}
    # Every look file carries every param a TMVS preset sets (all but the colour look Lut/LutAmount, which presets do not
    # touch): the host's apply_look (tmf-shaderpack looks.rs) sets only the keys a file has and leaves the rest as they
    # were, while a TMVS preset replaces the whole state. Values: tmvs_presetdump (applyPreset + applyIntensity).
    values = {}
    for row in csv.DictReader(io.StringIO(presets_csv)):
        values.setdefault((row["preset"], int(row["level"])), {})[row["key"]] = row["value"]
    # Not in a look: the colour look (Lut, LutAmount), the edge smoothing and TAA. AntiAliasing, TAAJitter, TAASharpen,
    # TAACrisp and TAARawSamples are installation settings (config.cpp:597-604 isSystemField, kept by applyPreset,
    # config.cpp:1643-1646); FXAA, SMAA and TAA are set from AntiAliasing in the game (settings.h:262-276 applyAntiAliasing).
    keys = [k for k in kinds if k not in ("Lut", "LutAmount", "AntiAliasing", "FXAA", "SMAA",
                                          "TAA", "TAAJitter", "TAASharpen", "TAACrisp", "TAARawSamples",
                                          "RoadSheenFix", "TextureFiltering", "Enabled", "DebugView", "VideoGrain")
            and k not in make_manifest.SYSTEM_HOST_KEYS and k not in {p["name"] for p in make_manifest.EXTRA_HOST_PARAMS}]
    os.makedirs(os.path.join(PACK, "looks"), exist_ok=True)
    for old in os.listdir(os.path.join(PACK, "looks")):
        if old.endswith(".ini"):
            os.remove(os.path.join(PACK, "looks", old))
    count = 0
    for (preset, level), vals in sorted(values.items(), key=lambda kv: (kv[0][0], kv[0][1])):
        lines = ["; TM Vibrant Shaders preset \"%s\" at Intensity %s, written by tools/opentmf/make_looks.py from"
                 % (preset, LEVELS[level].capitalize()),
                 "; src/config.cpp (applyPreset, applyIntensity). Only the keys this pack has.",
                 "[Info]", "Description=%s" % BLURBS.get(preset, preset), "[Preset]"]
        lines += ["%s=%s" % (k, fmt(vals[k], kinds[k])) for k in keys]
        body = "\n".join(lines) + "\n"
        names = ["%s-%s.ini" % (slug(preset), LEVELS[level])] + (["%s.ini" % slug(preset)] if level == 1 else [])
        for n in names:
            with open(os.path.join(PACK, "looks", n), "w", newline="\n") as f:
                f.write(body)
            count += 1
    print("%d looks written for %d presets" % (count, len({p for p, _ in values})))


if __name__ == "__main__":
    main()
