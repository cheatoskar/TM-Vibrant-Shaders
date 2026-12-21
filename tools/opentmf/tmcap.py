"""Reads a TMVS frame capture (.tmcap, src/framecap.h) for the OpenTMF pack checks, and writes what the offline
runner (tools/opentmf/wgsl-check) takes: the game's image as PNG, the depth as raw little-endian f32 in OpenTMF's
convention (reversed Z with an infinite far plane, 0 = sky: d = near / view_z) and frame.json with the prelude's
Frame values that a capture holds (size, field of view, sun on screen, sun colour).

    python tools/opentmf/tmcap.py info capture_444.tmcap [...]
    python tools/opentmf/tmcap.py export capture_444.tmcap out_dir
"""
import json
import math
import os
import struct
import sys

import numpy as np

NEAR = 0.1  # the near plane of the reversed depth we write (any value: linear_depth() undoes it)


def load(path):
    data = open(path, "rb").read()
    magic = data[:4]
    w, h = struct.unpack_from("<II", data, 4)
    view = np.array(struct.unpack_from("<16f", data, 12), dtype=np.float64).reshape(4, 4)
    proj = np.array(struct.unpack_from("<16f", data, 76), dtype=np.float64).reshape(4, 4)
    sun = struct.unpack_from("<4f", data, 140)
    (time,) = struct.unpack_from("<f", data, 156)
    off = 160
    sun_color = (1.0, 1.0, 1.0, 0.0)
    if magic == b"TMC2":
        sun_color = struct.unpack_from("<4f", data, off)
        off += 16
    color = np.frombuffer(data, np.uint8, w * h * 4, off).reshape(h, w, 4)
    depth = np.frombuffer(data, np.float32, w * h, off + w * h * 4).reshape(h, w)
    return dict(w=w, h=h, view=view, proj=proj, sun=sun, sun_color=sun_color, time=time, color=color, depth=depth)


def smoothstep(a, b, x):
    t = min(max((x - a) / (b - a), 0.0), 1.0)
    return t * t * (3.0 - 2.0 * t)


def frame_values(c):
    """The Frame values (docs/PLUGIN-API.md 8.3) as src/pipeline.cpp derives the sun's (c8)."""
    P, V = c["proj"], c["view"]
    # TrackMania's projection mirrors x (P00 < 0): OpenTMF's camera space has x to the right on screen.
    tan_x, tan_y = abs(1.0 / P[0, 0]), abs(1.0 / P[1, 1])
    sun_known = c["sun"][3] > 0.5
    sw = np.array(c["sun"][:3])
    # Row-vector convention: view = world * V; a direction ignores the translation row.
    sv = sw @ V[:3, :3]
    n = np.linalg.norm(sv)
    sv = sv / n if n > 0 else sv
    sv = sv * np.array([np.sign(P[0, 0]), np.sign(P[1, 1]), 1.0])
    su, svv, fade_in_front = 0.5, -1.0, 0.0
    if sun_known and sv[2] > 0.05:
        ndc_x = sv[0] * abs(P[0, 0]) / sv[2] + P[2, 0]
        ndc_y = sv[1] * abs(P[1, 1]) / sv[2] + P[2, 1]
        su, svv = ndc_x * 0.5 + 0.5, 0.5 - ndc_y * 0.5
    daylight = smoothstep(-0.05, 0.1, sw[1]) if sun_known else 1.0
    sc = c["sun_color"]
    return {
        "width": c["w"], "height": c["h"],
        "tan_half_fov": [tan_x, tan_y],
        "near": NEAR,
        "sun_uv": [su, svv],
        "sun_view": [float(sv[0]), float(sv[1]), float(sv[2])],
        "sun_above": daylight,
        "sun_color": [sc[0], sc[1], sc[2]] if sc[3] > 0.5 else [0.0, 0.0, 0.0],
        "time": c["time"],
    }


def view_z(c):
    """TMVS linearDepth: view z from the raw depth (infinite far plane), the sky as 0."""
    P = c["proj"]
    d = c["depth"].astype(np.float64)
    sky = d >= 0.999999 * min(P[2, 2], 1.0)
    z = P[3, 2] / np.minimum(d - P[2, 2], -1e-12)
    z[sky] = 0.0
    return z, sky


def export(path, out_dir):
    from PIL import Image
    c = load(path)
    os.makedirs(out_dir, exist_ok=True)
    rgb = c["color"][:, :, [2, 1, 0]]
    Image.fromarray(np.ascontiguousarray(rgb)).save(os.path.join(out_dir, "color.png"))
    z, sky = view_z(c)
    d = np.where(sky, 0.0, NEAR / np.maximum(z, NEAR)).astype("<f4")
    d.tofile(os.path.join(out_dir, "depth.r32"))
    fv = frame_values(c)
    with open(os.path.join(out_dir, "frame.json"), "w") as f:
        json.dump(fv, f, indent=1)
    zz = z[~sky]
    print("%s: %dx%d, sky %.0f %%, depth %.1f..%.1f m (median %.1f), sun uv %.2f,%.2f view z %.2f above %.2f" % (
        os.path.basename(path), c["w"], c["h"], 100.0 * sky.mean(), zz.min() if zz.size else 0, zz.max() if zz.size else 0,
        np.median(zz) if zz.size else 0, fv["sun_uv"][0], fv["sun_uv"][1], fv["sun_view"][2], fv["sun_above"]))


def main():
    cmd = sys.argv[1]
    if cmd == "info":
        for p in sys.argv[2:]:
            c = load(p)
            fv = frame_values(c)
            z, sky = view_z(c)
            print("%s %dx%d sun %s colour %s uv %.2f,%.2f vz %.2f sky %.0f%% P22 %.6f P32 %.4f mean rgb %s" % (
                os.path.basename(p), c["w"], c["h"], ["%.2f" % v for v in c["sun"]], ["%.2f" % v for v in c["sun_color"]],
                fv["sun_uv"][0], fv["sun_uv"][1], fv["sun_view"][2], 100 * sky.mean(), c["proj"][2, 2], c["proj"][3, 2],
                c["color"][:, :, :3].reshape(-1, 3).mean(0).round(0)))
    elif cmd == "export":
        export(sys.argv[2], sys.argv[3])


if __name__ == "__main__":
    main()
