"""Checks that every D3DPOOL_DEFAULT resource the pipeline owns is released before a device Reset.

A render target, texture, surface, buffer or query left alive makes IDirect3DDevice9::Reset fail with
D3DERR_INVALIDCALL; the game then retries every 3 s and hangs (2.0.0-dev: the TAA overlay mask,
m_overlay, was missing from destroyTargets and every switch to fullscreen hung). This script reads the
members of class Pipeline (src/pipeline.h) of those types and fails when one is not named in the
functions that run before a Reset (src/pipeline.cpp: destroyTargets, releaseProfile, releaseForReset).

MSAA's targets (src/msaa.h) are surfaces of their own, not gfx::Targets (gfx::releaseLiveTargets does not
see them): every IDirect3DSurface9 member of msaa::Targets must be released in releaseTargets
(src/msaa.cpp), and the plugin's onPreReset must call msaa::releaseDevice.

Run:  python tools/check_reset_release.py      (exit code 1 on a miss; runs with every build)
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# Members that point at something the pipeline does not own (nothing to release).
BORROWED = {
    "m_materialTexture": "this frame's mask: m_materials or the input's",
}
RESOURCE = re.compile(
    r"^\s*(gfx::Target|IDirect3D(?:Texture|CubeTexture|VolumeTexture|Surface|VertexBuffer|IndexBuffer|Query|StateBlock)9\s*\*)\s*"
    r"(m_\w+)\s*(\[[^\]]*\])?\s*(=[^;]*)?;", re.M)
FUNCTIONS = ["destroyTargets", "releaseProfile", "releaseForReset"]


def body(source, name, prefix="Pipeline::"):
    at = source.find("void %s%s(" % (prefix, name))
    if at < 0:
        sys.exit("check_reset_release: %s%s not found" % (prefix, name))
    start = source.index("{", at)
    depth = 0
    for i in range(start, len(source)):
        if source[i] == "{":
            depth += 1
        elif source[i] == "}":
            depth -= 1
            if depth == 0:
                return source[start:i]
    return source[start:]


def main():
    with open(os.path.join(ROOT, "src", "pipeline.h"), encoding="utf-8") as f:
        header = f.read()
    with open(os.path.join(ROOT, "src", "pipeline.cpp"), encoding="utf-8") as f:
        source = f.read()
    released = "\n".join(body(source, name) for name in FUNCTIONS)
    members = [m.group(2) for m in RESOURCE.finditer(header)]
    if len(members) < 40:
        sys.exit("check_reset_release: only %d resource members found in src/pipeline.h; the pattern needs a look" % len(members))
    missing = [m for m in members if m not in BORROWED and not re.search(r"\b%s\b" % re.escape(m), released)]
    if missing:
        for m in missing:
            print("check_reset_release: Pipeline::%s is not released in %s: a device Reset (fullscreen switch, "
                  "window resize) fails while it lives" % (m, " / ".join(FUNCTIONS)))
        return 1
    print("check_reset_release: %d pipeline resources, all released before a Reset" % len(members))
    return check_msaa()


def check_msaa():
    with open(os.path.join(ROOT, "src", "msaa.h"), encoding="utf-8") as f:
        header = f.read()
    with open(os.path.join(ROOT, "src", "msaa.cpp"), encoding="utf-8") as f:
        source = f.read()
    with open(os.path.join(ROOT, "src", "plugin.cpp"), encoding="utf-8") as f:
        plugin = f.read()
    at = header.find("struct Targets {")
    if at < 0:
        sys.exit("check_reset_release: msaa::Targets not found in src/msaa.h")
    targets = header[at:header.index("};", at)]
    members = re.findall(r"IDirect3DSurface9\*\s*(\w+)\s*=", targets)
    if len(members) < 4:
        sys.exit("check_reset_release: only %d surfaces found in msaa::Targets; the pattern needs a look" % len(members))
    released = body(source, "releaseTargets", "")
    missing = [m for m in members if not re.search(r"g_targets\.%s\b" % re.escape(m), released)]
    for m in missing:
        print("check_reset_release: msaa::Targets::%s is not released in releaseTargets (src/msaa.cpp): a device Reset fails "
              "while it lives" % m)
    if "msaa::releaseDevice();" not in body(plugin, "onPreReset", ""):
        print("check_reset_release: onPreReset (src/plugin.cpp) does not call msaa::releaseDevice()")
        return 1
    if missing:
        return 1
    print("check_reset_release: %d MSAA surfaces, all released before a Reset" % len(members))
    return 0


if __name__ == "__main__":
    sys.exit(main())
