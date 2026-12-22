"""The mod, the TrackMania 2 build and the OpenTMF plugin carry one version number.

    python tools/check_versions.py             the numbers in the sources agree
    python tools/check_versions.py 2.3.0       and they are this release's (a suffix like -rc.1 is left out), which the
                                               changelog, the release notes and the ModLoader's text name
"""
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PLACES = (("CMakeLists.txt", r"project\(tm_vibrant_shaders VERSION ([0-9.]+)"),
          ("maniaplanet/CMakeLists.txt", r"project\(tmvs_maniaplanet VERSION ([0-9.]+)"),
          ("opentmf/native/src/opentmf_main.cpp", r'#define TMVS_VERSION "([^"]+)"'),
          ("tools/opentmf/make_manifest.py", r'"version": "([^"]+)"'))
TEXTS = (("CHANGELOG.md", r"(?m)^## %s\b"), ("RELEASE_NOTES.md", r"(?m)^## .*\b%s\b"), ("packaging/version.yaml", r"changelog: '- %s:"))


def read(rel):
    with open(os.path.join(ROOT, rel), encoding="utf-8") as f:
        return f.read()


def main(args):
    found = {"opentmf/tmvs-look/plugin.json": json.loads(read("opentmf/tmvs-look/plugin.json"))["version"]}
    for rel, pattern in PLACES:
        m = re.search(pattern, read(rel))
        found[rel] = m.group(1) if m else "none"
    for rel, version in found.items():
        print("%-40s %s" % (rel, version))
    if len(set(found.values())) != 1:
        sys.exit("error: the versions differ")
    if args:
        if not re.fullmatch(r"\d+\.\d+\.\d+(-[0-9A-Za-z.-]+)?", args[0]):
            sys.exit("error: %r is not a version" % args[0])
        base = args[0].split("-")[0]
        if base not in found.values():
            sys.exit("error: the sources say %s, not %s" % (found["CMakeLists.txt"], base))
        for rel, pattern in TEXTS:
            if not re.search(pattern % re.escape(base), read(rel)):
                sys.exit("error: %s does not name %s" % (rel, base))
        if "-" not in args[0] and re.search(r"(?m)^## %s\b.*unreleased" % re.escape(base), read("CHANGELOG.md")):
            sys.exit("error: CHANGELOG.md still says unreleased, it needs the date")


if __name__ == "__main__":
    main(sys.argv[1:])
