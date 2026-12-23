"""Pixel noise check: is TMVS's image noisier than the game's own?

    python tools/noisecheck.py [--preview build/Release/tmvs_preview.exe] [--captures DIR] [--out DIR]
                               [--preset Realistic] [--limit 1.25] [--passes] [cases...]

A case is NNN (a capture number, the whole frame in a 4 x 3 grid of regions) or NNN:x0,y0,x1,y1 (one
region in pixels). For each capture the previewer renders it once through the pipeline (the capture's
own HDR, added light and materials, MSAA as in game: FXAA off) and writes the game's image (--before).

The measure: speckles, per mille of the pixels where the game's image is smooth (its 5 x 5
neighbourhood spans under 12 levels of luma: road, walls, sky; edges and texture detail stay out, so a
crisper edge from Sharpen isn't counted as noise). A speckle is a pixel whose luma lies 2 or more
levels off the mean of its four neighbours (absolute Laplacian >= 8; the output dither's one level
against banding hardly ever gets there). TMVS adds noise where it has more than --limit times the
game's speckles and at least 2 per mille more. With --passes every failing case is rendered again with one effect off
at a time (Sharpen, AO, sun shadows, long shadows, GI, reflections, bloom, film grain) and the table
says which effect brings it back under the limit.

Exit code 1 if a region fails: run it after changes to the passes (the captures are mine, not in the
repo; the previewer from this build). Stadium captures get --blocks 8 (the engine's water height), else
the previewer guesses water from colour and mirrors the grey asphalt.
"""
import argparse
import os
import subprocess
import sys

import numpy as np
from PIL import Image

EFFECTS = [
    ("Sharpen", "Sharpen=0"),
    ("AO", "AOStrength=0"),
    ("Sun shadows", "ShadowStrength=0"),
    ("Long shadows", "LongShadows=0"),
    ("GI", "GlobalIllumination=0"),
    ("Reflections", "Reflections=0 WaterSurfaces=0 Wetness=0"),
    ("Bloom", "Bloom=0"),
    ("Film grain", "FilmGrain=0"),
    ("Volumetric", "GodRays=0 VolumetricLight=0 VolumetricClouds=0"),
    ("Haze", "FogDensity=0 HazeDistance=0"),
    ("Grass", "GrassDetail=0 MowingStripes=0"),
    ("Highlights", "HighlightBoost=0 CleanHighlights=0 BorderGlow=0"),
    ("Sky", "SkyEnhance=0 CloudAmount=0"),
]


def luma(path):
    a = np.asarray(Image.open(path).convert("RGB")).astype(np.float32)
    return a[..., 0] * 0.2126 + a[..., 1] * 0.7152 + a[..., 2] * 0.0722


def flatMask(game):
    """Where the game's image is smooth: its 5 x 5 neighbourhood spans under 12 levels of luma (no edge,
    no texture detail). Noise shows there; a crisper edge (Sharpen) is not noise and stays out."""
    from numpy.lib.stride_tricks import sliding_window_view
    p = np.pad(game, 2, mode="edge")
    win = sliding_window_view(p, (5, 5))
    return (win.max(axis=(2, 3)) - win.min(axis=(2, 3))) < 12.0


def lap(l, box, mask):
    x0, y0, x1, y1 = box
    r = l[y0:y1, x0:x1]
    m = mask[y0 + 1:y1 - 1, x0 + 1:x1 - 1]
    if m.sum() < 500:
        return None
    a = np.abs(r[1:-1, 1:-1] * 4 - r[:-2, 1:-1] - r[2:, 1:-1] - r[1:-1, :-2] - r[1:-1, 2:])
    # Speckles: pixels 2+ levels off their four neighbours on average (the output dither's +-1 level
    # against banding hardly ever gets there), per mille of the smooth pixels.
    return float((a[m] >= 8.0).mean() * 1000.0)


def regions(w, h, box):
    if box:
        return [box]
    out = []
    for j in range(3):
        for i in range(4):
            out.append((i * w // 4, j * h // 3, (i + 1) * w // 4, (j + 1) * h // 3))
    return out


SKIP = ("Video", "Vr", "Trail", "Planet", "BlackHole", "Aurora", "Photo", "Minimap", "Split", "TAA", "Legacy", "Lens", "Weather", "Cinematic",
        "NeonTrail", "Dof", "Bokeh", "Focus", "DepthOfField", "MotionBlur", "Star", "SkyRotation", "SkyEffect", "TargetFPS", "Fsr", "RenderScale",
        "OverlapFix", "EvenBlockLight", "RealisticClouds", "WaterSplash", "AntiAliasing", "AutoQuality", "LampSkyHalos", "SkyEnhance", "Spray", "Lightning", "Wind")


def iniSettings(path):
    """settings.ini's [Settings] as Key=Value words (what the player has), without the ones no still frame shows."""
    out, sec = [], None
    try:
        lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
    except OSError:
        return ""
    for line in lines:
        line = line.strip()
        if line.startswith("["):
            sec = line
        elif sec == "[Settings]" and "=" in line:
            k, v = line.split("=", 1)
            if v and " " not in v and not k.startswith(SKIP):
                out.append(f"{k}={v}")
    return " ".join(out)


def render(args, cap, jobs, before=None):
    capfile = os.path.join(args.captures, f"capture_{cap}.tmcap")
    jobfile = os.path.join(args.out, f"noise_jobs_{cap}.txt")
    with open(jobfile, "w") as f:
        for out, extra in jobs:
            # Paths relative to --out (the batch line is limited to 2047 characters).
            line = f"{os.path.basename(out)} cap={os.path.abspath(capfile)} preset={args.preset.replace(' ', '_')} {args.ini} FXAA=0 {extra}"
            if len(line) > 2040:
                sys.exit(f"batch line too long ({len(line)}): shorten --out or the settings")
            f.write(line + "\n")
    cmd = [args.preview, capfile, os.path.join(args.out, "noise_x.bmp"), "--batch", jobfile]
    if before:
        cmd += ["--before", before]
    if not args.noblocks:
        cmd += ["--blocks", "8"]
    if args.shaders:
        cmd += ["--shaders", args.shaders]  # tmvs.hlsl from there (compiled at the start: minutes)
    if not args.nocasters:
        cmd += ["--casters", "splat"]  # caster maps from the capture itself, as the game has its meshes'
    r = subprocess.run(cmd, cwd=args.out, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"previewer failed on {cap}:\n{r.stdout[-1500:]}\n{r.stderr[-1500:]}")


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    p = argparse.ArgumentParser()
    p.add_argument("--preview", default=os.path.join(root, "build", "Release", "tmvs_preview.exe"))
    p.add_argument("--captures", default=os.path.join(os.path.expanduser("~"), "Documents", "TrackMania", "TMVS"))
    p.add_argument("--out", default=os.path.join(root, "build", "noisecheck"))
    p.add_argument("--preset", default="Realistic")
    p.add_argument("--limit", type=float, default=1.25)
    p.add_argument("--passes", action="store_true")
    p.add_argument("--noblocks", action="store_true", help="no --blocks 8 (not a Stadium capture)")
    p.add_argument("cases", nargs="*", default=["200", "201", "202", "211", "215", "217", "218", "219", "225", "226", "235", "236", "238", "239"])
    p.add_argument("--shaders", help="compile the shaders from this folder (an older or changed tmvs.hlsl)")
    p.add_argument("--nocasters", action="store_true", help="no caster maps (previewers before --casters splat)")
    p.add_argument("--noini", action="store_true", help="the preset alone, not settings.ini's values")
    args = p.parse_args()
    args.ini = "" if args.noini else iniSettings(os.path.join(args.captures, "settings.ini"))
    os.makedirs(args.out, exist_ok=True)
    failed = 0
    print(f"{'case':<28} {'game':>6} {'tmvs':>6} {'ratio':>6}  verdict")
    for case in args.cases:
        cap, _, b = case.partition(":")
        box = tuple(int(v) for v in b.split(",")) if b else None
        game = os.path.join(args.out, f"noise_{cap}_game.bmp")
        tmvs = os.path.join(args.out, f"noise_{cap}_tmvs.bmp")
        render(args, cap, [(tmvs, "")], before=game)
        lg, lt = luma(game), luma(tmvs)
        mask = flatMask(lg)
        bad = []
        for reg in regions(lg.shape[1], lg.shape[0], box):
            g, t = lap(lg, reg, mask), lap(lt, reg, mask)
            if g is None:
                continue  # hardly a smooth pixel there
            ok = t <= g * args.limit or t - g < 2.0
            name = f"{cap}:{reg[0]},{reg[1]},{reg[2]},{reg[3]}"
            print(f"{name:<28} {g:6.1f} {t:6.1f} {t / max(g, 0.1):6.2f}  {'ok' if ok else 'NOISIER'}")
            if not ok:
                bad.append((reg, g, t))
        failed += len(bad)
        if bad and args.passes:
            jobs = [(os.path.join(args.out, f"noise_{cap}_no{k}.bmp"), extra) for k, (_, extra) in enumerate(EFFECTS)]
            render(args, cap, jobs)
            for reg, g, t in bad:
                parts = []
                for k, (label, _) in enumerate(EFFECTS):
                    v = lap(luma(jobs[k][0]), reg, mask)
                    parts.append(f"{label} off {v:.2f}")
                print(f"    {reg}: " + ", ".join(parts))
    print(f"{failed} region(s) noisier than the game's image")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
