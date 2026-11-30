"""Regression sheets: the same captures through two builds of the previewer, side by side.

"Fixing one part breaks another": before a change goes to the game, this renders a fixed set of my
captures (car, grass and shadows, water, road halo, grates, sky and glass) with the previewer of two
builds (or two shader folders) and my settings.ini, and writes per capture one labelled sheet (build A |
build B, and their difference below, amplified) plus a difference number. Anything that moves outside
the part the change is about is a regression.

    python tools/regress.py --a ..\\wt-base --b . --label-a HEAD --label-b grates
    python tools/regress.py --a . --b . --shaders-b shaders      # embedded shaders against the files on disk
    python tools/regress.py ... --crop 367:1060,700,1260,900      # a full-size crop of one capture too

--a / --b: a worktree (its build\\Release\\tmvs_preview.exe) or the exe itself.
--settings: the [Settings] of that settings.ini as --set Key=Value (default: my game's settings.ini,
  read only). --set Key=Value adds or overrides one for both builds, --set-a / --set-b for one side
  (one build against itself with a setting changed: the sheets show what that setting touches).
--captures: capture numbers (default the fixed set below), from --capdir (default my game's TMVS folder,
  read only: the previewer's log goes to the output folder, TMVS_PREVIEW_DIR).
Writes into --out (default Downloads\\TM-Horizon-Test\\tmvs-regress): <n>.png per capture, crop_<n>.png,
summary.txt and summary.csv. Exit code 1 when a capture's mean difference passes --fail-above.

Needs Python 3 with numpy and Pillow.
"""
import argparse
import csv
import os
import subprocess
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HOME = os.path.expanduser("~")
DEFAULT_CAPDIR = os.path.join(HOME, "Documents", "TrackMania", "TMVS")
DEFAULT_OUT = os.path.join(HOME, "Downloads", "TM-Horizon-Test", "tmvs-regress")
# What each capture of the fixed set stands for.
DEFAULT_SET = {
    348: "road halo",
    349: "road halo",
    350: "sky / glass",
    352: "sky / glass",
    356: "grass and shadows",
    358: "grass and shadows",
    359: "water",
    360: "car",
    364: "car, grate under it",
    367: "grates (start block)",
}


def preview_exe(path):
    if os.path.isfile(path):
        return os.path.abspath(path)
    exe = os.path.join(path, "build", "Release", "tmvs_preview.exe")
    if not os.path.isfile(exe):
        sys.exit("regress: no previewer at %s (build it first)" % exe)
    return os.path.abspath(exe)


def settings_args(path):
    """[Settings] of a settings.ini as --set Key=Value."""
    args = []
    if not path:
        return args
    section = None
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.strip()
            if line.startswith("["):
                section = line
            elif section == "[Settings]" and "=" in line and not line.startswith(";"):
                key, value = line.split("=", 1)
                args += ["--set", "%s=%s" % (key.strip(), value.strip().replace(" ", ""))]
    return args


def render(exe, label, captures, capdir, out, extra, shaders):
    """One previewer run for all captures (one shader compile); returns {n: path of the image}."""
    folder = os.path.join(out, "frames", label)
    os.makedirs(folder, exist_ok=True)
    jobs = os.path.join(folder, "jobs.txt")
    images = {}
    with open(jobs, "w", encoding="utf-8") as f:
        for n in captures:
            cap = os.path.join(capdir, "capture_%d.tmcap" % n)
            image = os.path.join(folder, "%d.bmp" % n)
            if os.path.exists(image):
                os.remove(image)
            f.write("%s cap=%s\n" % (image, cap))
            images[n] = image
    first = os.path.join(capdir, "capture_%d.tmcap" % captures[0])
    cmd = [exe, first, os.path.join(folder, "unused.bmp")] + extra + ["--batch", jobs]
    if shaders:
        cmd += ["--shaders", shaders]
    env = dict(os.environ, TMVS_PREVIEW_DIR=folder)
    result = subprocess.run(cmd, env=env, capture_output=True, text=True)
    with open(os.path.join(folder, "run.txt"), "w", encoding="utf-8") as f:
        f.write(" ".join('"%s"' % c if " " in c else c for c in cmd) + "\n\n" + result.stdout + "\n" + result.stderr)
    missing = [n for n, p in images.items() if not os.path.exists(p)]
    if result.returncode != 0 or missing:
        print("regress: %s: the previewer returned %d, missing %s (see %s)" % (label, result.returncode, missing, os.path.join(folder, "run.txt")))
    return {n: p for n, p in images.items() if os.path.exists(p)}


def font(size):
    for name in ("segoeui.ttf", "arial.ttf", "DejaVuSans.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            pass
    return ImageFont.load_default()


def metrics(a, b):
    d = np.abs(a.astype(np.int16) - b.astype(np.int16))
    m = d.max(axis=2)
    mse = float((d.astype(np.float64) ** 2).mean())
    return {
        "mean": float(d.mean()),
        "changed": float((m > 2).mean() * 100.0),
        "max": int(m.max()),
        "psnr": 99.0 if mse == 0 else 10.0 * np.log10(255.0 ** 2 / mse),
    }, m


def heat(m, gain):
    v = np.clip(m.astype(np.float32) * gain / 255.0, 0.0, 1.0)
    rgb = np.stack([v, v * 0.55, v * 0.15], axis=2)
    rgb[m == 0] = 0.06
    return (rgb * 255).astype(np.uint8)


def sheet(n, what, a, b, la, lb, stats, m, gain, path, scale=0.5):
    h, w = a.shape[:2]
    sw, sh = int(w * scale), int(h * scale)
    big, small = font(22), font(16)
    bar = 34
    canvas = Image.new("RGB", (sw * 2, bar + sh + bar + sh), (24, 24, 24))
    canvas.paste(Image.fromarray(a).resize((sw, sh), Image.LANCZOS), (0, bar))
    canvas.paste(Image.fromarray(b).resize((sw, sh), Image.LANCZOS), (sw, bar))
    canvas.paste(Image.fromarray(heat(m, gain)).resize((sw, sh), Image.BOX), (0, bar * 2 + sh))
    d = ImageDraw.Draw(canvas)
    d.text((8, 5), "A: %s" % la, font=big, fill=(255, 255, 255))
    d.text((sw + 8, 5), "B: %s" % lb, font=big, fill=(255, 255, 255))
    d.text((8, bar + sh + 6), "capture %d (%s): difference x%g, mean %.3f/255, %.2f%% of pixels by more than 2, max %d, PSNR %.1f dB"
           % (n, what, gain, stats["mean"], stats["changed"], stats["max"], stats["psnr"]), font=small, fill=(255, 220, 120))
    if stats["max"] == 0:
        d.text((sw + 40, bar * 2 + sh + sh // 2 - 20), "identical", font=font(40), fill=(120, 220, 120))
    else:
        # Bottom right: where they differ most, full size, A above B.
        cw, ch = min(sw, w), min(sh // 2, h)
        step = 16
        hm = m[: h - h % step, : w - w % step].reshape(h // step, step, w // step, step).sum(axis=(1, 3))
        kx, ky = max(1, cw // step), max(1, ch // step)
        best, at = -1, (0, 0)
        cs = np.pad(hm, ((1, 0), (1, 0))).cumsum(0).cumsum(1)
        for y in range(0, hm.shape[0] - ky + 1):
            row = cs[y + ky, kx:] - cs[y, kx:] - cs[y + ky, :-kx] + cs[y, :-kx]
            x = int(row.argmax())
            if row[x] > best:
                best, at = row[x], (x * step, y * step)
        x0, y0 = at
        canvas.paste(Image.fromarray(a[y0:y0 + ch, x0:x0 + cw]), (sw, bar * 2 + sh))
        canvas.paste(Image.fromarray(b[y0:y0 + ch, x0:x0 + cw]), (sw, bar * 2 + sh + ch))
        d.text((sw + 6, bar * 2 + sh + 4), "A, where they differ most (%d,%d, full size)" % (x0, y0), font=small, fill=(255, 255, 255))
        d.text((sw + 6, bar * 2 + sh + ch + 4), "B", font=small, fill=(255, 255, 255))
    canvas.save(path)


def crop_sheet(n, a, b, la, lb, box, path, zoom=2):
    x0, y0, x1, y1 = box
    ca, cb = a[y0:y1, x0:x1], b[y0:y1, x0:x1]
    _, m = metrics(ca, cb)
    w, h = (x1 - x0) * zoom, (y1 - y0) * zoom
    bar = 30
    canvas = Image.new("RGB", (w * 3, h + bar), (24, 24, 24))
    for i, img in enumerate((ca, cb, heat(m, 8))):
        canvas.paste(Image.fromarray(img).resize((w, h), Image.NEAREST), (i * w, bar))
    d = ImageDraw.Draw(canvas)
    f = font(18)
    for i, t in enumerate(("A: %s" % la, "B: %s" % lb, "difference x8")):
        d.text((i * w + 6, 5), "%s  (capture %d, %d,%d-%d,%d)" % (t, n, x0, y0, x1, y1) if i == 0 else t, font=f, fill=(255, 255, 255))
    canvas.save(path)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--a", required=True)
    p.add_argument("--b", required=True)
    p.add_argument("--label-a", default="A")
    p.add_argument("--label-b", default="B")
    p.add_argument("--shaders-a")
    p.add_argument("--shaders-b")
    p.add_argument("--captures", help="comma-separated capture numbers")
    p.add_argument("--capdir", default=DEFAULT_CAPDIR)
    p.add_argument("--settings", default=os.path.join(DEFAULT_CAPDIR, "settings.ini"), help="'' for the previewer's default preset")
    p.add_argument("--set", action="append", default=[])
    p.add_argument("--set-a", action="append", default=[], help="Key=Value for build A only (two settings with one build)")
    p.add_argument("--set-b", action="append", default=[], help="Key=Value for build B only")
    p.add_argument("--out", default=DEFAULT_OUT)
    p.add_argument("--gain", type=float, default=8.0, help="how much the difference image is amplified")
    p.add_argument("--crop", action="append", default=[], help="n:x0,y0,x1,y1")
    p.add_argument("--fail-above", type=float, default=None, help="exit 1 when a mean difference (0..255) passes this")
    args = p.parse_args()

    captures = [int(c) for c in args.captures.split(",")] if args.captures else list(DEFAULT_SET)
    captures = [n for n in captures if os.path.exists(os.path.join(args.capdir, "capture_%d.tmcap" % n))]
    if not captures:
        sys.exit("regress: none of the captures is in %s" % args.capdir)
    os.makedirs(args.out, exist_ok=True)
    extra = settings_args(args.settings) if args.settings else []
    for kv in args.set:
        extra += ["--set", kv]
    exe_a, exe_b = preview_exe(args.a), preview_exe(args.b)
    la = "%s (%s)" % (args.label_a, os.path.basename(os.path.dirname(os.path.dirname(os.path.dirname(exe_a)))) or exe_a)
    lb = "%s (%s)" % (args.label_b, os.path.basename(os.path.dirname(os.path.dirname(os.path.dirname(exe_b)))) or exe_b)
    extra_a = extra + [x for kv in args.set_a for x in ("--set", kv)]
    extra_b = extra + [x for kv in args.set_b for x in ("--set", kv)]
    if args.set_a:
        la += " " + " ".join(args.set_a)
    if args.set_b:
        lb += " " + " ".join(args.set_b)
    frames_a = render(exe_a, "a", captures, args.capdir, args.out, extra_a, args.shaders_a)
    frames_b = render(exe_b, "b", captures, args.capdir, args.out, extra_b, args.shaders_b)
    crops = {}
    for c in args.crop:
        n, box = c.split(":")
        crops.setdefault(int(n), []).append(tuple(int(v) for v in box.split(",")))

    rows, worst = [], 0.0
    for n in captures:
        if n not in frames_a or n not in frames_b:
            rows.append((n, DEFAULT_SET.get(n, ""), None))
            continue
        a = np.asarray(Image.open(frames_a[n]).convert("RGB"))
        b = np.asarray(Image.open(frames_b[n]).convert("RGB"))
        stats, m = metrics(a, b)
        what = DEFAULT_SET.get(n, "")
        sheet(n, what, a, b, la, lb, stats, m, args.gain, os.path.join(args.out, "%d.png" % n))
        for k, box in enumerate(crops.get(n, [])):
            crop_sheet(n, a, b, la, lb, box, os.path.join(args.out, "crop_%d%s.png" % (n, "" if k == 0 else "_%d" % k)))
        rows.append((n, what, stats))
        worst = max(worst, stats["mean"])

    lines = ["A: %s  %s" % (la, exe_a), "B: %s  %s" % (lb, exe_b),
             "settings: %s%s" % (args.settings or "(preset default)", ", " + " ".join(args.set) if args.set else ""), ""]
    lines.append("%-8s %-24s %12s %14s %6s %8s" % ("capture", "what", "mean/255", "pixels >2 (%)", "max", "PSNR"))
    with open(os.path.join(args.out, "summary.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["capture", "what", "mean", "changed_percent", "max", "psnr"])
        for n, what, s in rows:
            if s is None:
                lines.append("%-8d %-24s %s" % (n, what, "not rendered"))
                w.writerow([n, what, "", "", "", ""])
                continue
            lines.append("%-8d %-24s %12.4f %14.3f %6d %8.1f" % (n, what, s["mean"], s["changed"], s["max"], s["psnr"]))
            w.writerow([n, what, "%.4f" % s["mean"], "%.3f" % s["changed"], s["max"], "%.1f" % s["psnr"]])
    text = "\n".join(lines) + "\n"
    with open(os.path.join(args.out, "summary.txt"), "w", encoding="utf-8") as f:
        f.write(text)
    print(text + "sheets: %s" % args.out)
    if args.fail_above is not None and worst > args.fail_above:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
