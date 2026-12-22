"""Checks an OpenTMF package ZIP the way TM Horizon's hub and OpenTMF's installer will, and the library in it.

    python tools/opentmf/check_package.py <zip> [...]

Taken from horizon-client's tools/opentmf_release.py, where the checks have their own tests; keep them alike.
"""
import json
import os
import re
import struct
import sys
import zipfile

PLATFORMS = ("windows-x64", "linux-x64", "android-arm64")
EXPORTS = {"otmf_plugin_info", "otmf_plugin_init"}
VERSION_RX = re.compile(r"\d+\.\d+\.\d+")


class Refused(Exception):
    """The package must not go out."""


def need(ok, text):
    if not ok:
        raise Refused(text)


def elf_info(data):
    """(machine, exported names, has a symbol table, smallest alignment of the loaded parts)"""
    need(data[:6] == b"\x7fELF\x02\x01", "not a 64-bit ELF library")
    machine = struct.unpack_from("<H", data, 18)[0]
    phoff, shoff = struct.unpack_from("<QQ", data, 32)
    phsize, phnum, shsize, shnum = struct.unpack_from("<HHHH", data, 54)
    align = min(struct.unpack_from("<Q", data, phoff + i * phsize + 48)[0] for i in range(phnum)
                if struct.unpack_from("<I", data, phoff + i * phsize)[0] == 1)
    names, symtab = set(), False
    for i in range(shnum):
        at = shoff + i * shsize
        kind = struct.unpack_from("<I", data, at + 4)[0]
        symtab = symtab or kind == 2
        if kind != 11:  # .dynsym
            continue
        off, size, link = struct.unpack_from("<QQI", data, at + 24)
        strings = struct.unpack_from("<Q", data, shoff + link * shsize + 24)[0]
        for sym in range(off, off + size, 24):
            name, info, _, section = struct.unpack_from("<IBBH", data, sym)
            if section != 0 and section < 0xFF00 and info >> 4 in (1, 2):  # defined here, global or weak
                start = strings + name
                names.add(data[start:data.index(b"\0", start)].decode("ascii"))
    return machine, names, symtab, align


def pe_info(data):
    """(machine, exported names)"""
    need(data[:2] == b"MZ", "not a Windows DLL")
    pe = struct.unpack_from("<I", data, 60)[0]
    need(data[pe:pe + 4] == b"PE\0\0", "not a Windows DLL")
    machine, sections = struct.unpack_from("<HH", data, pe + 4)
    opt = pe + 24
    need(struct.unpack_from("<H", data, opt)[0] == 0x20B, "not a 64-bit DLL")
    table = opt + struct.unpack_from("<H", data, pe + 20)[0]

    def at(rva):
        for i in range(sections):
            size, va, raw_size, raw = struct.unpack_from("<IIII", data, table + i * 40 + 8)
            if va <= rva < va + max(size, raw_size):
                return rva - va + raw
        raise Refused("broken DLL")

    exports = struct.unpack_from("<I", data, opt + 112)[0]
    names = set()
    if exports:
        d = at(exports)
        count = struct.unpack_from("<I", data, d + 24)[0]
        table_of_names = at(struct.unpack_from("<I", data, d + 32)[0]) if count else 0
        for i in range(count):
            start = at(struct.unpack_from("<I", data, table_of_names + i * 4)[0])
            names.add(data[start:data.index(b"\0", start)].decode("ascii"))
    return machine, names


def check_library(data, platform, version):
    if platform == "windows-x64":
        machine, names = pe_info(data)
        need(machine == 0x8664, "not built for x64")
    else:
        machine, names, symtab, align = elf_info(data)
        need(machine == {"linux-x64": 62, "android-arm64": 183}[platform], "not built for %s" % platform)
        need(not symtab, "not stripped (-s)")
        need(platform != "android-arm64" or align >= 0x4000, "not aligned for 16 KB pages")
    need(names == EXPORTS, "exports %s, not only %s" % (sorted(names)[:6], sorted(EXPORTS)))
    need(version.encode() in data, "does not contain its version %s: an old build?" % version)


def check_package(path):
    """What the hub and OpenTMF's installer want of a ZIP (tm-hub-mono, sources/opentmf.ts)."""
    name = os.path.basename(path)
    m = re.fullmatch(r"([a-z0-9][a-z0-9-]*?)-(\d+\.\d+\.\d+)-(%s)\.zip" % "|".join(PLATFORMS), name)
    need(m, "%s: not <id>-<version>-<platform>.zip" % name)
    pid, version, platform = m.groups()
    try:
        with zipfile.ZipFile(path) as z:
            files = {i.filename: z.read(i) for i in z.infolist()}
        need("plugin.json" in files, "no plugin.json at the top")
        meta = json.loads(files["plugin.json"].decode("utf-8"))
        need(meta.get("id") == pid, "plugin.json has id %s" % meta.get("id"))
        need(meta.get("version") == version, "plugin.json has version %s" % meta.get("version"))
        need(meta.get("kind") == "native", "kind is not native")
        need(type(meta.get("abi")) is int and meta["abi"] >= 1, "no abi")
        need("opentmf" in meta.get("games", []), "games has no opentmf")
        need(VERSION_RX.fullmatch(meta.get("min_host", "")), "min_host is not x.y.z")
        library = meta.get("binaries", {}).get(platform)
        need(library in files, "no library for %s" % platform)
        icon = files.get(meta.get("icon"))
        need(icon and icon[:8] == b"\x89PNG\r\n\x1a\n", "no PNG icon")
        need(len(icon) <= 1 << 20 and max(struct.unpack_from(">II", icon, 16)) <= 1024, "icon too large")
        check_library(files[library], platform, version)
    except Refused as e:
        raise Refused("%s: %s" % (name, e))


def main(paths):
    need(paths, "no ZIP given")
    for path in paths:
        check_package(path)
        print("ok %s" % os.path.basename(path))


if __name__ == "__main__":
    try:
        main(sys.argv[1:])
    except Refused as e:
        sys.exit("error: %s" % e)
