"""Writes opentmf/native/src/tmvs_tables.inc: the tables the OpenTMF menu (opentmf/native) needs, taken from the
mod's own sources so names, texts, ranges, defaults and preset values are the same as in the game.

    python tools/opentmf/make_menu_tables.py

Sources:
  src/config.cpp      the field table (TMVS_FIELD: key, label, group, kind, member, min, max), in its order
  src/settings.h      the Settings defaults (machine settings and what a share code leaves out)
  src/menu.cpp        tooltipFor's texts (kTips) and the preset cards' lines (kBuiltIn)
  tools/opentmf/presets.csv   every field of every built-in preset at every Intensity level (tmvs_presetdump:
                      applyPreset + applyIntensity, written by make_looks.py)
  opentmf/tmvs-look/plugin.json   which keys the pack has as params (the menu sets those through shader_set_*)
"""
import csv
import json
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
OUT = os.path.join(ROOT, "opentmf", "native", "src", "tmvs_tables.inc")  # and tmvs_tables.h


def read(rel):
    return open(os.path.join(ROOT, rel), encoding="utf-8").read()


def c_float(v):
    s = repr(float(v))
    if "e" not in s and "." not in s:
        s += ".0"
    return s + "f"


def main():
    config = read("src/config.cpp")
    table = config[config.index("const std::vector<Field>& fields()"):config.index("#undef TMVS_FIELD")]
    fields = []
    for m in re.finditer(r'TMVS_FIELD\("(\w+)", "((?:[^"\\]|\\.)*)", "([^"]+)", (\w+), (\w+), ([-0-9.]+)f, ([-0-9.]+)f\)', table):
        key, label, cat, kind, member, mn, mx = m.groups()
        line = config[:config.index(m.group(0))].count("\n") + 1
        fields.append(dict(key=key, label=label, cat=cat, kind=kind, member=member, min=mn, max=mx, line=line))
    assert len(fields) > 170, len(fields)

    settings = read("src/settings.h")
    defaults = {}
    for m in re.finditer(r'^\s*(bool|int|float)\s+(\w+)(\[3\])?\s*=\s*([^;]+);', settings, re.M):
        typ, member, arr, value = m.groups()
        value = value.strip()
        if arr:
            vals = [float(x.strip().rstrip("f")) for x in value.strip("{}").split(",")]
        elif typ == "bool":
            vals = [1.0 if value == "true" else 0.0]
        else:
            vals = [float(value.rstrip("f"))]
        defaults[member] = vals

    menu = read("src/menu.cpp")
    tips_block = menu[menu.index("} kTips[] = {"):menu.index("for (const auto& t : kTips)")]
    tips = dict(re.findall(r'\{"(\w+)", ("(?:[^"\\]|\\.)*")\}', tips_block))
    # Texts that are wrong in OpenTMF. It has no TMVS folder, and its graphics card encoders run through ffmpeg too.
    old = "needs ffmpeg.exe in your TMVS folder or on PATH and can slow the export."
    assert old in tips["VideoEncoder"]
    tips["VideoEncoder"] = tips["VideoEncoder"].replace(old, "can slow the export. Both need ffmpeg: its path is set in the launcher.")
    # It blends finished 8-bit pictures, and there is no HDR10.
    assert "HDR" in tips["VideoHdr"] and "HDR" in tips["VideoOwnFrames"]
    tips["VideoHdr"] = '"SDR (blended): mixes several pictures into one video frame, which looks softer.\\nSDR (classic): mixes them as the game does."'
    tips["VideoOwnFrames"] = '"Mixes several pictures into one video frame, which looks softer. Off: mixes them as the game does."'
    # The moon changes at once there, not with the next map.
    assert tips["EngineMoon"].endswith(' (next map)"')
    tips["EngineMoon"] = tips["EngineMoon"].replace(" (next map)", "")
    builtin_block = menu[menu.index("const BuiltInInfo kBuiltIn[] = {"):menu.index("const BuiltInInfo* builtInInfo")]
    builtin = re.findall(r'\{"([^"]+)", ("(?:[^"\\]|\\.)*"), (\d)\}', builtin_block)
    assert len(builtin) == 15, builtin

    presets = {}
    with open(os.path.join(HERE, "presets.csv"), newline="") as f:
        for row in csv.DictReader(f):
            presets.setdefault((row["preset"], int(row["level"])), {})[row["key"]] = row["value"]

    manifest = json.load(open(os.path.join(ROOT, "opentmf", "tmvs-look", "plugin.json")))
    pack = {p["name"]: p for p in manifest["shader"]["params"]}

    # SkyColorDrop: a preset value without an ini key or menu row (tools/presetdump.cpp prints it); the pack has it.
    extra = [dict(key="SkyColorDrop", label="Sky colour drop", cat="Sky", kind="Float", member="", min="0", max="30", line=0)]
    every = fields + extra

    raw = {}
    with open(os.path.join(HERE, "presets_raw.csv"), newline="") as f:
        for row in csv.DictReader(f):
            raw.setdefault(row["preset"], {})[row["key"]] = row["value"]
    with open(os.path.join(HERE, "kept.csv"), newline="") as f:
        kept = {row["key"] for row in csv.DictReader(f)}
    assert len(raw) == 15 and kept, "run tools/presetdump.cpp with --raw and --kept first"
    keys = {f["key"] for f in every}
    for name in pack:
        assert name in keys or name in ("Lut", "LutAmount", "Enabled", "DebugView", "SplitPhotoLabels", "MapFileNames") or name.startswith("Photo"), "pack param without a TMVS field: " + name
    passes = [q["name"] for q in manifest["shader"]["passes"] if "name" in q]
    luts = [l["name"] for l in manifest["shader"]["luts"]]

    def vec(v):
        v = [float(x) for x in v.split(";")]
        return "{%s}" % ",".join(c_float(x) for x in (v + [0.0, 0.0, 0.0])[:3])

    kinds = {"Float": "kFloat", "Bool": "kBool", "Color": "kColor", "Int": "kInt"}
    head = ["// Generated by tools/opentmf/make_menu_tables.py from src/config.cpp, src/settings.h, src/menu.cpp,",
            "// tools/opentmf/presets*.csv, kept.csv and opentmf/tmvs-look/plugin.json. Do not edit.",
            "#pragma once", "", "namespace tmvs {", "",
            "enum Kind { kFloat, kBool, kColor, kInt };",
            "enum PackType { kPackNone, kPackFloat, kPackInt, kPackVec4 };",
            "struct FieldDef {",
            "    const char* key;", "    const char* label;", "    const char* category;", "    Kind kind;",
            "    float min, max;", "    float def[3];   // src/settings.h default", "    const char* tip; // src/menu.cpp tooltipFor",
            "    bool inPack;     // a param of the pack (shader_set_*), named as the key",
            "    PackType packType; // its type in plugin.json: which shader_set_* takes it",
            "    bool hostKey;    // the pack binds it to the host key tmvs.<key>",
            "    bool kept;       // applyPreset keeps it (an installation setting)",
            "    int line;        // src/config.cpp line of the field (0: not in the table)", "};",
            "struct BuiltInInfo {", "    const char* name;", "    const char* slug; // the pack's look file", "    const char* blurb;",
            "    int cost;", "};", "",
            "enum FieldId {"]
    head += ["    F_%s," % f["key"] for f in every]
    head += ["};", "",
             "constexpr int kFieldCount = %d;" % len(every),
             "constexpr int kPresetCount = %d;" % len(builtin),
             "constexpr int kPassCount = %d;" % len(passes),
             "constexpr int kPackLutCount = %d;" % len(luts),
             "extern const FieldDef kFields[kFieldCount];",
             "extern const char* const kOtherTips[][2];",
             "extern const int kOtherTipCount;",
             "extern const BuiltInInfo kBuiltIn[kPresetCount];",
             "extern const float kPresetValues[kPresetCount][4][kFieldCount][3];",
             "extern const float kPresetRaw[kPresetCount][kFieldCount][3];",
             "extern const char* const kPasses[kPassCount];",
             "extern const char* const kPackLuts[kPackLutCount];",
             "", "} // namespace tmvs", ""]
    out = ["// Generated by tools/opentmf/make_menu_tables.py. Do not edit.", "// clang-format off",
           '#include "tmvs_tables.h"', "", "namespace tmvs {", "", "const FieldDef kFields[kFieldCount] = {"]
    for f in every:
        d = defaults.get(f["member"]) if f["member"] else None
        if d is None:
            d = [float(x) for x in presets[("Vibrant", 1)][f["key"]].split(";")]
        d = (d + [0.0, 0.0, 0.0])[:3]
        ptype = pack[f["key"]]["type"] if f["key"] in pack else None
        ptype = {None: "kPackNone", "float": "kPackFloat", "bool": "kPackInt", "int": "kPackInt", "enum": "kPackInt",
                 "color": "kPackVec4", "vec4": "kPackVec4"}[ptype]
        out.append('    {"%s", "%s", "%s", %s, %s, %s, {%s}, %s, %s, %s, %s, %s, %d},' % (
            f["key"], pack.get(f["key"], f)["label"] if f["key"] == "VideoOwnFrames" else f["label"], f["cat"], kinds[f["kind"]], c_float(f["min"]), c_float(f["max"]),
            ", ".join(c_float(x) for x in d), tips.get(f["key"], "nullptr"), "true" if f["key"] in pack else "false",
            ptype, "true" if pack.get(f["key"], {}).get("host") == "tmvs." + f["key"] else "false",
            "true" if f["key"] in kept else "false", f["line"]))
    out.append("};")
    out.append("")
    out.append("// src/menu.cpp tooltipFor: the texts that are not a field's.")
    other = [(k, t) for k, t in tips.items() if k not in keys]
    out.append("const char* const kOtherTips[][2] = {")
    out += ['    {"%s", %s},' % (k, t) for k, t in other]
    out.append("};")
    out.append("const int kOtherTipCount = %d;" % len(other))
    out.append("")
    out.append("// src/menu.cpp kBuiltIn, in src/config.h's Preset order.")
    out.append("const BuiltInInfo kBuiltIn[kPresetCount] = {")
    for name, blurb, cost in builtin:
        s = re.sub(r"[^a-z0-9]+", "-", name.lower()).strip("-")
        out.append('    {"%s", "%s", %s, %s},' % (name, s, blurb, cost))
    out.append("};")
    out.append("")
    out.append("// applyPreset + applyIntensity for every built-in preset and level (Low, Medium, High, Extreme).")
    out.append("const float kPresetValues[kPresetCount][4][kFieldCount][3] = {")
    for name, _, _ in builtin:
        out.append("  { // %s" % name)
        for level in range(4):
            out.append("    {%s}," % ",".join(vec(presets[(name, level)][f["key"]]) for f in every))
        out.append("  },")
    out.append("};")
    out.append("")
    out.append("// applyPreset alone (the base of a map's code, config.cpp lookFromCompact and mapTag).")
    out.append("const float kPresetRaw[kPresetCount][kFieldCount][3] = {")
    for name, _, _ in builtin:
        out.append("    {%s}, // %s" % (",".join(vec(raw[name][f["key"]]) for f in every), name))
    out.append("};")
    out.append("")
    out.append("const char* const kPasses[kPassCount] = {%s};" % ", ".join('"%s"' % x for x in passes))
    out.append("const char* const kPackLuts[kPackLutCount] = {%s};" % ", ".join('"%s"' % x for x in luts))
    out.append("")
    out.append("} // namespace tmvs")
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", newline="\n") as f:
        f.write("\n".join(out) + "\n")
    with open(OUT.replace(".inc", ".h"), "w", newline="\n") as f:
        f.write("\n".join(head))
    print("%s: %d fields (%d in the pack, %d kept), %d presets, %d tips" % (OUT, len(every), sum(1 for f in every if f["key"] in pack),
                                                                       sum(1 for f in every if f["key"] in kept), len(builtin), len(tips)))


if __name__ == "__main__":
    main()
