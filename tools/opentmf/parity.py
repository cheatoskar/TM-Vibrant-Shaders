"""Parity check: the OpenTMF pack (opentmf/tmvs-look, run by tools/opentmf/wgsl-check) against the mod's own HLSL
passes (tmvs_preview), effect by effect, on real frame captures.

    python tools/opentmf/parity.py <tmvs_preview.exe> <tmvs-wgsl-check.exe> <work dir> <capture.tmcap> [...]

Both sides get the same game image. The previewer runs with every effect that is not a screen pass switched off
(lighting, shadows, sky, haze, weather, reflections: the NEUTRAL_LIGHT keys below), without the game's float image
(--nohdr), materials (--nomat) and G-buffer (--nogbuf), and with a copy of shaders/tmvs.hlsl (written into the work
dir; the mod's own file stays as it is) whose lighting pass returns the game's image linearised and nothing else.
Without that the lighting pass still tames the sun glare the game baked into upward-facing white (always on, needs
world normals: not a screen pass; OpenTMF draws its own light). So both sides start from the same HDR image, as
the pack does with the host's improved look off. A case then sets one effect (or a preset's screen effects) on both sides. Results: <work dir>/
results.md (one line per case and capture, appended) and for a few cases (KEEP) the image pairs at half size in
<work dir>/pairs.
"""
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
PACK = os.path.join(ROOT, "opentmf", "tmvs-look")
sys.path.insert(0, HERE)
import tmcap  # noqa: E402

# Everything of TMVS that is not one of the pack's screen passes, off.
NEUTRAL_LIGHT = ("ShadowStrength=0 LongShadows=0 AOStrength=0 NeonLight=0 CarHeadlights=0 GlobalIllumination=0 SunLight=0 "
                 "AmbientTint=0 SkyMode=0 SkyEnhance=0 SunGlow=0 SkyNight=0 CloudAmount=0 VolumetricClouds=0 FogDensity=0 "
                 "FogSunScatter=0 GodRays=0 VolumetricLight=0 HighlightBoost=0 BorderGlow=0 LampGlare=0 LampHaze=0 Rain=0 "
                 "Snow=0 Wetness=0 Puddles=0 SnowCover=0 Lightning=0 LensDrops=0 Spray=0 Reflections=0 WaterSurfaces=0 "
                 "GrassDetail=0 MowingStripes=0 NeonTrail=0 MotionBlur=0 TAA=0 FXAA=0 AntiAliasing=0 GameHdr=0 "
                 "EngineLights=0 GameMaterials=0 RenderScale=1")
# The pack's screen effects at their neutral values (both sides).
NEUTRAL_SCREEN = ("Exposure=0 AutoExposure=0 Contrast=1 Saturation=1 Vibrance=0 Temperature=0 Tint=0 Lift=0 Gamma=1 Gain=1 "
                  "SplitToning=0 ToneKnee=0.5 Bloom=0 LensFlare=0 ChromaticAberration=0 Vignette=0 FilmGrain=0 "
                  "DepthOfField=0 Sharpen=0 CinematicOnlyInReplays=0 SunColor=1,0.85,0.6 SkyColor=0.55,0.7,1 GameSunColor=0.5")

# (case, settings on both sides). The preset cases are built below.
EFFECTS = [
    ("neutral", ""),
    ("exposure", "Exposure=0.6"),
    ("auto-exposure", "AutoExposure=1"),
    ("auto-exposure-night-sky", "AutoExposure=1 SkyMode=2"),
    ("auto-exposure-ring-world", "AutoExposure=1 SkyMode=5 SkyEffectSize=1"),
    ("contrast", "Contrast=1.3"),
    ("saturation", "Saturation=1.5"),
    ("vibrance", "Vibrance=0.8"),
    ("white-balance", "Temperature=0.5 Tint=-0.4"),
    ("lift-gamma-gain", "Lift=0.04 Gamma=1.2 Gain=1.15"),
    ("split-toning", "SplitToning=1"),
    ("split-toning-game-sun", "SplitToning=1 GameSunColor=1"),
    ("split-toning-black-hole", "SplitToning=1 GameSunColor=1 SkyMode=3 SkyEffectSize=1"),
    ("tone-knee", "ToneKnee=0.85"),
    ("bloom", "Bloom=0.3 BloomRadius=0.9"),
    ("chromatic-aberration", "ChromaticAberration=1"),
    ("vignette", "Vignette=0.8"),
    ("film-grain", "FilmGrain=0.15"),
    ("sharpen", "Sharpen=1"),
    ("depth-of-field", "DepthOfField=1 FocusDistance=12 BokehSize=14"),
]
# (case, TMVS preset name, Intensity level 0..3, look file of the pack)
PRESETS = [
    ("preset-vibrant-medium", "Vibrant", 1, "vibrant-medium.ini"),
    ("preset-vibrant-extreme", "Vibrant", 3, "vibrant-extreme.ini"),
    ("preset-realistic-medium", "Realistic", 1, "realistic-medium.ini"),
    ("preset-golden-hour-high", "Golden_Hour", 2, "golden-hour-high.ini"),
    ("preset-dreamy-medium", "Dreamy", 1, "dreamy-medium.ini"),
    ("preset-night-medium", "Night", 1, "night-medium.ini"),
    ("preset-replay-cinema-extreme", "Replay_Cinema", 3, "replay-cinema-extreme.ini"),
]
# The LUT case: a warm test look (the previewer takes it with --lut, globally).
LUT_CASE = ("lut", "")
# Light above white: the game's image x16 on both sides (a second shader copy, --input-scale 16 for the pack) and
# Exposure -4 (after bloom and flare: the picture comes out about as bright as without), so the lens flare (light
# above 2.5 on 1/8 resolution, after the bloom's soft threshold: x4 was not enough) and the bloom's threshold see
# HDR values. TMVS' tone curve takes the wide shoulder (3.0) only with the game's float image, which the previewer
# does not get here: GameHdr=0 on the pack's side as well.
HDR_SCALE = 16.0
HDR_CASES = [
    ("hdr-neutral", "Exposure=-4"),
    ("hdr-lens-flare", "Exposure=-4 LensFlare=1"),
    ("hdr-bloom", "Exposure=-4 Bloom=0.3 BloomRadius=0.9"),
]


# Image pairs kept (half size, PNG: TMVS, pack, difference x8) for these cases; the full-size images of every case
# are deleted after its capture (about 1 GB a capture otherwise).
KEEP = ("neutral", "depth-of-field", "hdr-lens-flare", "preset-vibrant-medium", "preset-replay-cinema-extreme")


def shrink_and_clean(work, cname, cases):
    from PIL import Image
    for case in cases:
        names = ["%s-%s-%s" % (case, cname, s) for s in ("tmvs.bmp", "pack.png", "diff.png")]
        for n in names:
            full = os.path.join(work, n)
            if not os.path.exists(full):
                continue
            if case in KEEP:
                im = Image.open(full).convert("RGB")
                im.resize((im.width // 2, im.height // 2), Image.BILINEAR).save(
                    os.path.join(work, "pairs", n.rsplit(".", 1)[0] + ".png"))
            os.remove(full)


def mood_of(sun_color):
    luma = 0.2126 * sun_color[0] + 0.7152 * sun_color[1] + 0.0722 * sun_color[2]
    if luma < 0.5:
        return 3
    if sun_color[2] < 0.5 * sun_color[0]:
        return 2
    return 1


def write_test_lut(path, n=17):
    """A warm film look: lifted, warmer shadows, a gentle S-curve, a little less blue."""
    with open(path, "w", newline="\n") as f:
        f.write("TITLE \"tmvs-parity-warm\"\nLUT_3D_SIZE %d\nDOMAIN_MIN 0 0 0\nDOMAIN_MAX 1 1 1\n" % n)
        for b in range(n):
            for g in range(n):
                for r in range(n):
                    c = [r / (n - 1), g / (n - 1), b / (n - 1)]
                    s = [x * x * (3 - 2 * x) * 0.6 + x * 0.4 for x in c]
                    s = [s[0] * 0.95 + 0.04, s[1] * 0.95 + 0.025, s[2] * 0.88 + 0.03]
                    f.write("%.6f %.6f %.6f\n" % tuple(min(max(x, 0.0), 1.0) for x in s))


def write_shaders(folder, scale):
    """A copy of the mod's shaders whose lighting pass returns the game's image linearised (x scale) and nothing else."""
    os.makedirs(folder, exist_ok=True)
    src = open(os.path.join(ROOT, "shaders", "tmvs.hlsl"), encoding="utf-8", newline="").read()
    start = src.index("float4 lighting(float2 uv, float2 vpos, uniform bool engine, uniform bool gameLight) {")
    line = "    float3 c = toLinear(cGame);"
    at = src.index(line, start) + len(line)
    eol = "\r\n" if "\r\n" in src else "\n"
    src = src[:at] + eol + "    [branch] if (u_Post.w > -0.5) return float4(c * %.3f, 1); // parity.py: the game's image only" % scale + src[at:]
    with open(os.path.join(folder, "tmvs.hlsl"), "w", encoding="utf-8", newline="") as f:
        f.write(src)
    for other in ("clips.hlsl", "SMAA.hlsl"):
        with open(os.path.join(ROOT, "shaders", other), "rb") as fi, open(os.path.join(folder, other), "wb") as fo:
            fo.write(fi.read())


def tool_sets(words):
    out = []
    for w in words.split():
        out += ["--set", w]
    return out


def main():
    preview, tool, work = sys.argv[1], sys.argv[2], sys.argv[3]
    caps = sys.argv[4:]
    os.makedirs(os.path.join(work, "pairs"), exist_ok=True)
    shaders = os.path.join(work, "shaders")
    shaders_hdr = os.path.join(work, "shaders-hdr")
    write_shaders(shaders, 1.0)
    write_shaders(shaders_hdr, HDR_SCALE)
    lut = os.path.join(work, "parity-warm.cube")
    write_test_lut(lut)
    pack_sets = {p["name"] for p in json.load(open(os.path.join(PACK, "plugin.json")))["shader"]["params"]}
    rows = []
    for cap in caps:
        cname = os.path.splitext(os.path.basename(cap))[0].replace("capture_", "c")
        inp = os.path.join(work, cname)
        tmcap.export(cap, inp)
        fv = json.load(open(os.path.join(inp, "frame.json")))
        mood = mood_of(fv["sun_color"])
        jobs, lut_jobs, hdr_jobs, mine = [], [], [], []
        for case, words in EFFECTS + [LUT_CASE]:
            out = os.path.join(work, "%s-%s-tmvs.bmp" % (case, cname))
            line = "%s cap=%s %s %s %s" % (out, cap, NEUTRAL_LIGHT, NEUTRAL_SCREEN, words)
            (lut_jobs if case == "lut" else jobs).append(line)
            sets = tool_sets(" ".join(w for w in (NEUTRAL_SCREEN + " " + words).split() if w.split("=")[0] in pack_sets))
            mine.append((case, out, sets + ["--set", "GameHdr=0"] + (["--lut", lut, "--set", "Lut=0", "--set", "LutAmount=1"] if case == "lut" else []), None))
        for case, words in HDR_CASES:
            out = os.path.join(work, "%s-%s-tmvs.bmp" % (case, cname))
            hdr_jobs.append("%s cap=%s %s %s %s" % (out, cap, NEUTRAL_LIGHT, NEUTRAL_SCREEN, words))
            sets = tool_sets(" ".join(w for w in (NEUTRAL_SCREEN + " " + words).split() if w.split("=")[0] in pack_sets))
            mine.append((case, out, sets + ["--set", "GameHdr=0", "--input-scale", str(HDR_SCALE)], None))
        for case, preset, level, look in PRESETS:
            out = os.path.join(work, "%s-%s-tmvs.bmp" % (case, cname))
            jobs.append("%s cap=%s preset=%s intensity=%d %s" % (out, cap, preset, level, NEUTRAL_LIGHT))
            mine.append((case, out, ["--set", "GameHdr=0", "--set", "CinematicOnlyInReplays=0"], os.path.join(PACK, "looks", look)))
        batch = os.path.join(work, "jobs-%s.txt" % cname)
        with open(batch, "w") as f:
            f.write("\n".join(jobs) + "\n")
        lut_batch = os.path.join(work, "jobs-%s-lut.txt" % cname)
        with open(lut_batch, "w") as f:
            f.write("\n".join(lut_jobs) + "\n")
        hdr_batch = os.path.join(work, "jobs-%s-hdr.txt" % cname)
        with open(hdr_batch, "w") as f:
            f.write("\n".join(hdr_jobs) + "\n")
        common = [preview, cap, os.path.join(work, "unused.bmp"), "--nohdr", "--nomat", "--nogbuf"]
        subprocess.run(common + ["--shaders", shaders, "--batch", batch], check=True, stdout=subprocess.DEVNULL)
        subprocess.run(common + ["--shaders", shaders, "--batch", lut_batch, "--lut", lut], check=True, stdout=subprocess.DEVNULL)
        subprocess.run(common + ["--shaders", shaders_hdr, "--batch", hdr_batch], check=True, stdout=subprocess.DEVNULL)
        for case, ref, sets, look in mine:
            png = ref.replace("-tmvs.bmp", "-pack.png")
            # AntiAliasing: NEUTRAL_LIGHT has it off for TMVS, the pack's own default is on (3 % of the pixels off by more than 4).
            cmd = [tool, "run", PACK, inp, png, "--tmvs-linear", "--mood", str(mood), "--set", "AntiAliasing=0"] + sets + (["--look", look] if look else [])
            subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            r = subprocess.run([tool, "compare", ref, png, "--diff", ref.replace("-tmvs.bmp", "-diff.png")], check=True,
                               capture_output=True, text=True)
            # How much the case changes the image at all (TMVS' own side against its neutral image): a match
            # is only worth something where this is large.
            base = os.path.join(work, "%s-%s-tmvs.bmp" % ("hdr-neutral" if case.startswith("hdr-") else "neutral", cname))
            size = "-"
            if case not in ("neutral", "hdr-neutral"):
                e = subprocess.run([tool, "compare", base, ref], check=True, capture_output=True, text=True).stdout.split()
                size = e[1]
            rows.append((case, cname, size, r.stdout.strip()))
            print("%-30s %-5s effect %-6s %s" % (case, cname, size, r.stdout.strip()), flush=True)
            results = os.path.join(work, "results.md")
            new = not os.path.exists(results)
            with open(results, "a", newline="\n") as f:
                if new:
                    f.write("| Case | Capture | Effect (mae against neutral, TMVS) | TMVS against pack (8-bit steps, RGB) |\n"
                            "|---|---|---|---|\n")
                f.write("| %s | %s | %s | %s |\n" % (case, cname, size, r.stdout.strip()))
        shrink_and_clean(work, cname, [m[0] for m in mine])


if __name__ == "__main__":
    main()
