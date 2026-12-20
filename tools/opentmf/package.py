"""Builds the OpenTMF shader pack's ZIP and its index entry (nothing is uploaded).

    python tools/opentmf/package.py <out dir>

<out dir>/tmvs-look-<version>-opentmf.zip: the content of opentmf/tmvs-look at the ZIP's root (OpenTMF's rule: no
wrapper folder). <out dir>/index-entry.json: the product entry for OpenTMF's plugin index (TMLoader api 1 with
game "OpenTMF"; every version key "<semver>+<platform>", here "+any": WGSL runs on every platform) with the ZIP's
SHA-256, ready to merge into the index by hand.
"""
import hashlib
import json
import os
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
PACK = os.path.normpath(os.path.join(HERE, "..", "..", "opentmf", "tmvs-look"))


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    manifest = json.load(open(os.path.join(PACK, "plugin.json")))
    version = manifest["version"]
    name = "tmvs-look-%s-opentmf.zip" % version
    path = os.path.join(out, name)
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        for root, _, files in os.walk(PACK):
            for f in sorted(files):
                full = os.path.join(root, f)
                z.write(full, os.path.relpath(full, PACK).replace(os.sep, "/"))
    digest = hashlib.sha256(open(path, "rb").read()).hexdigest()
    entry = {
        manifest["id"]: {
            "name": manifest["name"],
            "author": manifest["author"],
            "type": "modification",
            "kind": "shader",
            "description": manifest["description"],
            "icon_link": "https://cheatoskar.github.io/TM-Vibrant-Shaders/opentmf/icon.png",
            "homepage": manifest["homepage"],
            "versions": {
                "%s+any" % version: {
                    "platform": "any",
                    "abi": manifest["abi"],
                    "executable": "plugin.json",
                    "dependencies": [],
                    "download_link": "https://github.com/cheatoskar/TM-Vibrant-Shaders/releases/download/v%s/%s" % (version, name),
                    "hash_sha256": digest,
                    "changelog": "TMVS looks as an OpenTMF shader pack: all 15 presets at four Intensity levels (look + level), eased auto exposure and focus, depth of field in replays and the video export, neon and lamp glow bound to the host.",
                }
            },
        }
    }
    with open(os.path.join(out, "index-entry.json"), "w", newline="\n") as f:
        json.dump(entry, f, indent=2)
        f.write("\n")
    print("%s (%d bytes, sha256 %s)" % (path, os.path.getsize(path), digest))


if __name__ == "__main__":
    main()
