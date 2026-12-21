"""Writes SMAA's two look-up textures for the OpenTMF pack as PNG, byte for byte from the headers TMVS uploads
(src/smaa/AreaTex.h, src/smaa/SearchTex.h; src/pipeline.cpp ensureSmaa). SMAA is MIT (Jimenez et al.,
https://github.com/iryoku/smaa; THIRD_PARTY_NOTICES.md, "SMAA").

    python tools/opentmf/make_smaa_textures.py

The pack declares both with "srgb": false (the host then makes them Rgba8Unorm, not Rgba8UnormSrgb).
- textures/smaa_area.png: 160x560, the header's two bytes per texel in r and g (TMVS: A8L8, read .ra = first, second
  byte), b 0, a 255.
- textures/smaa_search.png: 64x16, the header's byte in r (TMVS: L8, read .r), g = b = r, a 255.
"""
import os
import re
import struct
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
OUT = os.path.join(ROOT, "opentmf", "tmvs-look", "textures")


def header_bytes(path, name):
    text = open(path, encoding="latin-1").read()
    body = text[text.index(name):]
    body = body[body.index("{") + 1:body.index("}")]
    return bytes(int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{2})", body))


def define(path, name):
    m = re.search(r"#define %s (\d+)" % name, open(path, encoding="latin-1").read())
    return int(m.group(1))


def write_png(path, w, h, rgba):
    def chunk(kind, data):
        c = kind + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + rgba[y * w * 4:(y + 1) * w * 4] for y in range(h))
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def main():
    os.makedirs(OUT, exist_ok=True)
    area_h = os.path.join(ROOT, "src", "smaa", "AreaTex.h")
    search_h = os.path.join(ROOT, "src", "smaa", "SearchTex.h")
    aw, ah = define(area_h, "AREATEX_WIDTH"), define(area_h, "AREATEX_HEIGHT")
    sw, sh = define(search_h, "SEARCHTEX_WIDTH"), define(search_h, "SEARCHTEX_HEIGHT")
    area = header_bytes(area_h, "areaTexBytes")
    search = header_bytes(search_h, "searchTexBytes")
    assert len(area) == aw * ah * 2, len(area)
    assert len(search) == sw * sh, len(search)
    write_png(os.path.join(OUT, "smaa_area.png"), aw, ah,
              b"".join(bytes((area[2 * i], area[2 * i + 1], 0, 255)) for i in range(aw * ah)))
    write_png(os.path.join(OUT, "smaa_search.png"), sw, sh,
              b"".join(bytes((v, v, v, 255)) for v in search))
    print("smaa_area.png %dx%d, smaa_search.png %dx%d" % (aw, ah, sw, sh))


if __name__ == "__main__":
    main()
