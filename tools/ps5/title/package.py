#!/usr/bin/env python3
"""Lays out the PS5 app: package.py <PS5_Vulkan> <the linked program> <out dir> [the renderer's assets] [--launcher]

<out dir>/<title id>/: eboot.bin (the program in the fake-signed container homebrew loaders start), sce_module/libc.prx
(PS5_Vulkan's clean-room module), sce_sys/param.json and icon0.png (drawn here), assets/mrp (what the setup made from the player's
disc, assets/generated/mrp, when it is there). With --launcher, <out dir> is rac-native-launcher's app: games/rac2/rac2.bin and
games/rac2/assets/mrp in it.
"""
import json
import math
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import zlib

TITLE_ID = "PPSA99402"
NAME = "rac2-native"


def icon(size=512):
    """A ringed planet on a dark sky."""
    rows = bytearray()
    c = size / 2
    for y in range(size):
        rows.append(0)
        for x in range(size):
            dx, dy = (x - c) / c, (y - c) / c
            r, g, b = 10 + 10 * (1 - dy), 14 + 8 * (1 - dy), 34 + 22 * (1 - dy)
            if (x * 7919 + y * 104729) % 4801 == 0:
                r = g = b = 210
            u, v = dx * 0.94 + dy * 0.34, dy * 0.94 - dx * 0.34  # (the ring's plane)
            ring = 0.62 < math.hypot(u, v / 0.24) < 0.86
            d = math.hypot(dx, dy)
            if d < 0.48:
                light = max(0.12, (-dx * 0.55 - dy * 0.6 + math.sqrt(max(0, 0.2304 - d * d)) * 1.2) / 0.62)
                band = 0.9 + 0.1 * math.sin(v * 26)
                r, g, b = 236 * light * band, 128 * light * band, 52 * light
            if ring and (d >= 0.48 or v > 0):
                r, g, b = 120, 206, 232
            rows += bytes(min(255, int(k)) for k in (r, g, b))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b""))


def param():
    return {
        "ageLevel": {"default": 0},
        "applicationCategoryType": 0,
        "applicationDrmType": "free",
        "attribute": 0,
        "attribute2": 0,
        "attribute3": 0,
        "conceptId": TITLE_ID[4:],
        "contentBadgeType": 1,
        "contentId": f"UP9000-{TITLE_ID}_00-RAC2NATIVETEST01",
        "contentVersion": "01.000.000",
        "downloadDataSize": 256,
        "gameIntent": {"permittedIntents": [{"intentType": "launchActivity"}]},
        "localizedParameters": {"defaultLanguage": "en-US", "en-US": {"titleName": NAME}},
        "masterVersion": "01.00",
        "pubtools": {"creationDate": "2026-12-26 00:00:00", "loudnessSnd0": "-28.00", "toolVersion": "2.00"},
        "requiredSystemSoftwareVersion": "0x0000000000000000",
        "sdkVersion": "0x0000000000000000",
        "titleId": TITLE_ID,
        "versionFileUri": "",
    }


def install(tool, program, app, assets):
    game = app / "games/rac2"
    if not os.environ.get("NEW_APP") and not (app / "eboot.bin").is_file():  # (NEW_APP: a folder to copy over the console's)
        sys.exit(f"{app}: not the launcher's app (its ps5/build.sh makes it)")
    game.mkdir(parents=True, exist_ok=True)
    subprocess.run([tool, "self", "--sign", "--in", program, "--out", game / "rac2.bin", "--magic", "0x1D3D154F"],
                   check=True, stdout=subprocess.DEVNULL)
    subprocess.run([tool, "self", "--inspect", "--file", game / "rac2.bin"], check=True, stdout=subprocess.DEVNULL)
    if not os.environ.get("NEW_APP") and assets.is_dir() and not (game / "assets/mrp").is_dir():
        shutil.copytree(assets, game / "assets/mrp")
    print(f"built: {game}")


def main():
    root, program, out = (pathlib.Path(a) for a in sys.argv[1:4])
    tool = root / "build/runtime-shim/ps5-native-tool"
    if sys.argv[-1] == "--launcher":
        return install(tool, program, out, pathlib.Path(sys.argv[4]))
    app = out / TITLE_ID
    # (the files made here only: a disc image or results copied beside them stay)
    (app / "sce_sys").mkdir(parents=True, exist_ok=True)
    (app / "sce_module").mkdir(exist_ok=True)
    (app / "data").mkdir(exist_ok=True)
    subprocess.run([tool, "self", "--sign", "--in", program, "--out", app / "eboot.bin", "--magic", "0x1D3D154F"],
                   check=True, stdout=subprocess.DEVNULL)
    shutil.copyfile(root / "runtime/libc.prx", app / "sce_module/libc.prx")
    (app / "sce_sys/param.json").write_text(json.dumps(param(), indent=2) + "\n")
    (app / "sce_sys/icon0.png").write_bytes(icon())
    if len(sys.argv) > 4 and pathlib.Path(sys.argv[4]).is_dir():
        shutil.copytree(sys.argv[4], app / "assets/mrp", dirs_exist_ok=True)
    for f in (app / "eboot.bin", app / "sce_module/libc.prx"):
        subprocess.run([tool, "self", "--inspect", "--file", f], check=True, stdout=subprocess.DEVNULL)
    print(f"built: {app}")


main()
