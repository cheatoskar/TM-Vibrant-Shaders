"""The material table of the 2006-engine games (TrackMania Nations ESWC, Sunrise, Original).

Reads every <Environment>\\Media\\Material\\*.Material.Gbx of the three games' GameData folders (loose
files in these games), takes the textures each material references (the GBX header's reference
table holds their file names in plain text), sorts the materials into classes and writes

  data/legacy-materials.csv          the table with its evidence (one row per material)
  src/legacymaterials_table.inc      the same for the mod (included by src/legacymaterials.cpp)

Why textures: on the 2006 engine every block material draws with its own copy of a shared shader
file ("TDiff_Spec_Nrm ... PC3.Shader.Gbx?318" or a copy without a file at all), and that copy holds
the material's textures (CPlugShaderApply +0xb0 count, +0xb4 list; see src/engine.cpp). The shader
file alone does not tell grass from road; the textures do.

Optional: --census DIR adds which materials a LegacyCensus run (tmvs-<game>.log) saw drawn.

Run (paths are the GameData folders):
  python tools/legacy_materials.py --eswc <ESWC>/GameData --sunrise <Sunrise>/GameData \
      --original <Original>/GameData [--census <folder with tmvs-*.log>]
  python tools/legacy_materials.py --check     (the table's own consistency, no game needed)
"""
import argparse
import csv
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(ROOT, "data", "legacy-materials.csv")
INC_PATH = os.path.join(ROOT, "src", "legacymaterials_table.inc")

# The environments each game brings (others in its GameData: menus, garage, the bench).
ENVIRONMENTS = {
    "eswc": ["Stadium", "Vehicles"],
    "sunrise": ["Bay", "Coast", "Island", "Vehicles"],
    "original": ["Alpine", "Rally", "Speed", "Vehicles"],
}

# Classes. "off": no screen-space reflection, no wet sheen, no puddles on it (the mod's stencil class
# Grass). "keep": as without the material (today's behaviour).
CLASSES = {
    "grass": "off", "dirt": "off", "dirtroad": "off", "sand": "off", "snow": "off", "rock": "off",
    "road": "keep", "ice": "keep", "water": "keep", "glass": "keep", "car": "keep",
    "transition": "keep", "deco": "keep",
}

# Textures that say nothing about the material: environment maps, Fresnel ramps, cloud shadows, the
# sea's bump map, shared lookup tables. They are left out of a material's signature (the game also
# swaps some of them per mood: Day\Clouds for DefaultClouds).
GENERIC_PREFIXES = ["default", "fresnel", "envfresnel", "cube", "hemispec", "hemireflec", "specular", "islandspecular", "meshdefault",
                    "seadudv", "alpineicefresnel"]
GENERIC_SUFFIXES = ["blendingclouds", "envlighting"]
GENERIC_PARTS = ["envmap", "specularcubic"]
GENERIC_NAMES = ["clouds"]


def generic(key):
    return (any(key.startswith(p) for p in GENERIC_PREFIXES) or any(key.endswith(p) for p in GENERIC_SUFFIXES) or
            any(p in key for p in GENERIC_PARTS) or key in GENERIC_NAMES)

# Rules by the material's name (first match wins), then a few by hand. Uncertain ones are marked.
OVERRIDES = {
    # name: (class, confidence, note)
    "StadiumGrassFence": ("grass", "sure", "the detail grass's blades (VDep Fence, alpha) around the camera: grass as Forever's"),
    "StadiumWarpGarden": ("grass", "sure", "grass textures with a garden stripe"),
    "BayWarpRoad": ("transition", "uncertain", "the outskirts' road over the grass textures: kept"),
    "BayWarpBeach": ("sand", "uncertain", "grass textures with a beach overlay"),
    "BayHarborGround": ("road", "uncertain", "harbour concrete"),
    "BayWarpCityGround": ("road", "uncertain", "city ground far out"),
    "CoastDecorBase": ("dirt", "uncertain", "dirt textures under the decoration"),
    "CoastCorniche": ("rock", "uncertain", "dirt textures with the corniche's wall overlay"),
    "CoastCornicheTransition": ("transition", "uncertain", "corniche to dirt: kept"),
    "CoastRoadTransition": ("transition", "uncertain", "road over the dirt textures: kept"),
    "CoastCircuitTransitionGrass": ("transition", "uncertain", "circuit to grass over the dirt textures: kept"),
    "CoastCircuitRumbleStrip": ("transition", "uncertain", "rumble strip over the dirt textures: kept"),
    "CoastCollisionDirt": ("dirt", "sure", "collision only, no texture: never drawn by name"),
    "CoastWarpGroundDetails": ("grass", "uncertain", "grass textures with ground details far out"),
    "CoastWarpForest": ("deco", "uncertain", "forest painted over the grass textures far out: kept"),
    "IslandDecorBase": ("grass", "uncertain", "grass textures under the decoration"),
    "IslandHotelBase": ("grass", "uncertain", "grass textures under the hotel"),
    "IslandTransitionGrass": ("grass", "uncertain", "grass textures with a transition overlay"),
    "IslandTransitionBeach": ("sand", "uncertain", "beach texture with a transition overlay"),
    "IslandCroisetteTransition": ("transition", "uncertain", "promenade over the grass textures: kept"),
    "IslandHighWayTransitions": ("transition", "uncertain", "highway over the grass textures: kept"),
    "IslandTarmacGrass": ("transition", "uncertain", "tarmac and grass textures: kept"),
    "IslandAirportTarmacTransition": ("transition", "uncertain", "tarmac to grass: kept"),
    "IslandWarpIsle": ("rock", "uncertain", "far islands over the grass textures"),
    "IslandWarpShore": ("rock", "uncertain", "far shore over the grass textures"),
    "IslandWarpAlpha": ("deco", "sure", "alpha decoration far out"),
    "AlpineIceBorders": ("transition", "uncertain", "ice and snow borders: kept"),
    "AlpineIceCanyon": ("ice", "uncertain", "ice canyon walls"),
    "AlpineSnowBorders": ("snow", "uncertain", "snow textures with a border overlay"),
    "AlpineSnowTreesShadows": ("snow", "sure", "snow textures (under the trees)"),
    "AlpineCollisionSnow": ("snow", "sure", "collision only, no texture: never drawn by name"),
    "AlpineTempleRocks": ("rock", "sure", "snow textures with the temple's rock overlay"),
    "DirtyRoad": ("dirtroad", "sure", "the dirt road"),
    "RallyGrass2Borders": ("grass", "uncertain", "grass texture with a border overlay"),
    "RallyLakeWaterBorders": ("transition", "uncertain", "the lake's border: kept"),
    "SpeedSandBorder": ("sand", "uncertain", "sand textures with a border overlay"),
    "SpeedParkingAsphalt": ("road", "sure", "parking asphalt"),
    "SpeedParkingTurbo": ("road", "sure", "parking turbo pad"),
}

RULES = [
    # (regex on the name, class, confidence)
    (r"UnderSea|SeaGround|SubSea", "deco", "uncertain"),  # under the water surface
    (r"Foam", "deco", "sure"),
    (r"Sea$|Sea\d*$|Water$|WarpLake$", "water", "sure"),
    (r"CarGlass|Glass|Windows", "glass", "sure"),
    (r"Car(Skin|Details|RearLights|Pilot|BrakeDisc)|^SportCar", "car", "sure"),
    (r"Grass", "grass", "sure"),
    (r"Dirt", "dirt", "sure"),
    (r"Sand", "sand", "sure"),
    (r"Beach", "sand", "sure"),
    (r"Snow", "snow", "sure"),
    (r"Ice", "ice", "sure"),
    (r"Cliff|Rocks?$|RocksDiffuse|Mountain|Canyon", "rock", "sure"),
    (r"Road|Asphalt|Tarmac|HighWay|Highway|Circuit|Turbo|Platform|Plateform|Croisette|Corniche|Bridge|Loop|Floor|Parking|Parvis|Route|Concrete",
     "road", "sure"),
]


def classify(name):
    if name in OVERRIDES:
        return OVERRIDES[name]
    for pattern, cls, confidence in RULES:
        if re.search(pattern, name):
            return cls, confidence, ""
    return "deco", "sure", ""


def basename(ref):
    """'Texture\\StadiumGrass1.Texture.gbx?70' -> 'stadiumgrass1' (as src/legacymaterials.cpp does)."""
    ref = ref.replace("/", "\\").split("\\")[-1]
    ref = ref.split("?")[0]
    return ref.split(".")[0].lower()


REF = re.compile(rb"([\x20-\x7e]{3,120}\.(?:Gbx|gbx|GBX))")


def material_refs(path):
    with open(path, "rb") as f:
        data = f.read()
    out = []
    for m in REF.findall(data):
        ref = re.sub(r"^[^A-Za-z0-9_]+", "", m.decode("ascii"))
        if ".Texture." in ref and ref not in out:
            out.append(ref)
    return out


def scan(game, game_data):
    rows = []
    for env in ENVIRONMENTS[game]:
        folder = os.path.join(game_data, env, "Media", "Material")
        if not os.path.isdir(folder):
            print(f"{game}: no {folder}", file=sys.stderr)
            continue
        for f in sorted(os.listdir(folder)):
            if not f.lower().endswith(".material.gbx"):
                continue
            name = f[: -len(".Material.Gbx")]
            textures = [basename(t) for t in material_refs(os.path.join(folder, f))]
            signature = [t for t in dict.fromkeys(textures) if not generic(t)]
            cls, confidence, note = classify(name)
            if env == "Vehicles" and cls not in ("glass", "car"):
                cls, confidence, note = "deco", "sure", "drawn with the cars (tyre marks, paint layers, light trail)"
            rows.append(dict(game=game, environment=env, material=name, cls=cls, confidence=confidence, signature=signature,
                             textures=textures, note=note, census=""))
    return rows


CENSUS = re.compile(r'census: shader (\w+) (\S+)(?: \(the tree\'s\))?(?: \(delayed\))? "([^"]*)" tree "[^"]*"(?: textures \d+: (.*?))?(?: -> .*)?$')


def census_sets(folder, game):
    sets = []
    for name in (f"tmvs-{game}.prev.log", f"tmvs-{game}.log"):
        path = os.path.join(folder, name)
        if not os.path.exists(path):
            continue
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                m = CENSUS.search(line.rstrip("\n"))
                if m and m.group(4):
                    sets.append({basename(t.strip()) for t in m.group(4).split(",") if t.strip() and not t.strip().startswith("(")})
    return sets


def write_csv(rows):
    os.makedirs(os.path.dirname(CSV_PATH), exist_ok=True)
    with open(CSV_PATH, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["game", "environment", "material", "class", "reflections", "confidence", "signature", "census", "note", "textures"])
        for r in rows:
            w.writerow([r["game"], r["environment"], r["material"], r["cls"], CLASSES[r["cls"]], r["confidence"], " ".join(r["signature"]),
                        r["census"], r["note"], " ".join(r["textures"])])


def read_csv():
    rows = []
    with open(CSV_PATH, encoding="utf-8") as f:
        for r in csv.DictReader(f):
            rows.append(dict(game=r["game"], environment=r["environment"], material=r["material"], cls=r["class"], confidence=r["confidence"],
                             signature=r["signature"].split(), note=r["note"], census=r["census"], textures=r["textures"].split()))
    return rows


def write_inc(rows):
    def strings(items):
        return ", ".join('"%s"' % i for i in items)

    lines = [
        "// Generated by tools/legacy_materials.py from the games' GameData (data/legacy-materials.csv). Do not edit by hand.",
        "#ifdef TMVS_LEGACY_GENERIC",
        "// Textures that tell no material (environment maps, Fresnel ramps, cloud shadows): left out of the signatures.",
        "constexpr const char* kGenericPrefixes[] = {%s};" % strings(GENERIC_PREFIXES),
        "constexpr const char* kGenericSuffixes[] = {%s};" % strings(GENERIC_SUFFIXES),
        "constexpr const char* kGenericParts[] = {%s};" % strings(GENERIC_PARTS),
        "constexpr const char* kGenericNames[] = {%s};" % strings(GENERIC_NAMES),
        "#else",
        "// game, environment, material, class, uncertain, signature (its textures that tell it, lower case, '|' between them).",
    ]
    for r in rows:
        if not r["signature"]:
            continue  # nothing to recognise it by (collision-only materials)
        lines.append('{"%s", "%s", "%s", LegacyClass::%s, %s, "%s"},' % (r["game"], r["environment"], r["material"], r["cls"].capitalize()
                     if r["cls"] != "dirtroad" else "DirtRoad", "true" if r["confidence"] == "uncertain" else "false", "|".join(r["signature"])))
    lines.append("#endif")
    with open(INC_PATH, "w", newline="\n", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")


def check(rows):
    """Every texture an 'off' material's signature uses is either only in 'off' materials, or the
    'keep' material that shares it has a bigger signature (so the most specific match keeps it)."""
    problems = 0
    for r in rows:
        if r["cls"] not in CLASSES:
            print(f"unknown class {r['cls']} for {r['material']}")
            problems += 1
    by_game = {}
    for r in rows:
        by_game.setdefault(r["game"], []).append(r)
    for game, items in by_game.items():
        for a in items:
            if CLASSES[a["cls"]] != "keep" or not a["signature"]:
                continue
            for b in items:
                if b is a or CLASSES[b["cls"]] != "off" or not b["signature"]:
                    continue
                if set(a["signature"]) <= set(b["signature"]) and len(a["signature"]) == len(b["signature"]):
                    print(f"{game}: {a['material']} (keep) and {b['material']} (off) have the same signature")
                    problems += 1
    return problems


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--eswc")
    ap.add_argument("--sunrise")
    ap.add_argument("--original")
    ap.add_argument("--census")
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    if a.check:
        rows = read_csv()
        n = check(rows)
        print(f"{len(rows)} materials, {sum(1 for r in rows if CLASSES[r['cls']] == 'off')} without reflections, {n} problems")
        return 1 if n else 0
    rows = []
    for game in ("eswc", "sunrise", "original"):
        folder = getattr(a, game)
        if folder:
            rows += scan(game, folder)
    if not rows:
        ap.error("give at least one GameData folder")
    if a.census:
        for game in ("eswc", "sunrise", "original"):
            seen = census_sets(a.census, game)
            for r in rows:
                if r["game"] == game and r["signature"]:
                    r["census"] = "seen" if any(set(r["signature"]) <= s for s in seen) else "not seen"
    write_csv(rows)
    write_inc(rows)
    n = check(rows)
    print(f"{len(rows)} materials -> {os.path.relpath(CSV_PATH, ROOT)}, {os.path.relpath(INC_PATH, ROOT)}; {n} problems")
    return 1 if n else 0


if __name__ == "__main__":
    sys.exit(main())
