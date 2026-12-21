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
    # Not part of a preset in TMVS: the machine settings and the colour look.
    values, seen = {}, {}
    for row in csv.DictReader(io.StringIO(presets_csv)):
        values.setdefault((row["preset"], int(row["level"])), {})[row["key"]] = row["value"]
        seen.setdefault(row["key"], set()).add(row["value"])
    # The screen keys are written as before. The host's world keys (tmvs.*) only where a preset or level changes them:
    # the rest are constants no preset touches (TMVS' default, the param's default), a look must not reset them.
    keys = [k for k in kinds if k not in ("GameHdr", "CinematicOnlyInReplays", "Lut", "LutAmount")
            and (k not in make_manifest.WORLD_KEYS or len(seen[k]) > 1)]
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
