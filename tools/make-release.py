#!/usr/bin/env python3
"""Slozi a zkontroluje soubory vydani z hotoveho buildu (idf.py build).

Vystup: <deska>.zip, release.json a texty licenci. Pri chybe konec 1, duvod na
stderr a zadny vystup. Zakazane retezce: tools/forbidden.txt a promenna prostredi
FORBIDDEN_STRINGS (jeden na radek); nalezeny retezec se nikdy nevypisuje.
--public-list-only: dry run without FORBIDDEN_STRINGS, for pull requests from forks.
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

import i18n

TOOLS = os.path.dirname(os.path.abspath(__file__))
BOARD = "waveshare-esp32-s3-lcd-1.54"
DRY_RUN_VERSION = "0.0.0"               # pull requests, never released
CHIP, CHIP_NAME, FLASH_SIZE = "esp32s3", "ESP32-S3", "16MB"
NVS_OFFSET, NVS_SIZE = 0x9000, 0x6000   # od prvniho vydani zavazne
LANG_OFFSET, LANG_SIZE = 0x310000, 0x1000   # fixed too, the installer writes the language there
SECTOR = 4096                           # zapis maze cele sektory
FORBIDDEN_MIN = 4
IMAGE_CHIP_ID, IMAGE_FLASH = 9, 4       # hlavicka obrazu: ESP32-S3, 16 MB
PARTS = (  # role v katalogu, klic ve flasher_args.json, soubor v archivu, offset
    ("bootloader", "bootloader", "bootloader.bin", 0x0),
    ("partitions", "partition-table", "partition-table.bin", 0x8000),
    ("app", "app", "app.bin", 0x10000),
)
LICENSE, NOTICES = "FIRMWARE-LICENSE.txt", "THIRD-PARTY-NOTICES.txt"


class ReleaseError(Exception):
    pass


def read(path):
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError as e:
        raise ReleaseError(f"nejde precist {path}: {e.strerror}") from None
    if not data:
        raise ReleaseError(f"prazdny soubor {path}")
    return data


def forbidden_strings(public_only):
    with open(os.path.join(TOOLS, "forbidden.txt"), encoding="ascii") as f:
        repo = [s.strip() for s in f if s.strip() and not s.startswith("#")]
    env = "" if public_only else os.environ.get("FORBIDDEN_STRINGS", "")
    extra = [s.strip() for s in env.splitlines() if s.strip()]
    if not repo or not (extra or public_only):
        raise ReleaseError("seznam zakazanych retezcu chybi nebo je prazdny")
    if any(len(s) < FORBIDDEN_MIN for s in repo + extra):
        raise ReleaseError("zakazany retezec je prilis kratky")
    return [s.lower().encode("utf-8") for s in repo + extra]


def partitions(raw):
    """(typ, podtyp, offset, velikost) z binarni tabulky oddilu; overi jeji MD5."""
    rows = []
    for pos in range(0, len(raw) - 31, 32):
        magic, kind, sub, offset, size, _, _ = struct.unpack_from("<HBBII16sI", raw, pos)
        if magic == 0xEBEB:   # zaznam se souctem vsech predchozich
            if rows and raw[pos + 16:pos + 32] == hashlib.md5(raw[:pos]).digest():
                return rows
            break
        if magic != 0x50AA:
            break
        rows.append((kind, sub, offset, size))
    raise ReleaseError("tabulka oddilu je poskozena")


def check_header(name, data):
    """Obraz bootloaderu nebo aplikace: cip, velikost flash a otisk na konci."""
    if (len(data) < 64 or data[0] != 0xE9 or data[3] >> 4 != IMAGE_FLASH
            or struct.unpack_from("<H", data, 12)[0] != IMAGE_CHIP_ID):
        raise ReleaseError(f"{name} neni obraz pro {CHIP_NAME} s flash {FLASH_SIZE}")
    if data[23] != 1 or hashlib.sha256(data[:-32]).digest() != data[-32:]:
        raise ReleaseError(f"{name} je poskozeny nebo neuplny")


def check_layout(parts, table):
    rows = partitions(table)
    if [r[2:] for r in rows if r[:2] == (1, 2)] != [(NVS_OFFSET, NVS_SIZE)]:
        raise ReleaseError("oddil NVS neni na zavaznem miste")
    if [r[2:] for r in rows if r[:2] == (1, 0x40)] != [(LANG_OFFSET, LANG_SIZE)]:
        raise ReleaseError("oddil LANG neni na zavaznem miste")
    app = next(p for p in parts if p["role"] == "app")
    slot = [r[3] for r in rows if r[:2] == (0, 0) and r[2] == app["offset"]]
    if len(slot) != 1 or app["size"] > slot[0]:
        raise ReleaseError("aplikace se nevejde do sveho oddilu")
    used = [("NVS", NVS_OFFSET, NVS_OFFSET + NVS_SIZE)]
    for p in parts:
        start = p["offset"] // SECTOR * SECTOR
        end = -(-(p["offset"] + p["size"]) // SECTOR) * SECTOR
        for name, other_start, other_end in used:
            if start < other_end and other_start < end:
                raise ReleaseError(f"cast {p['role']} se prekryva s {name}")
        used.append((p["role"], start, end))


def load_parts(build):
    args = json.loads(read(os.path.join(build, "flasher_args.json")))
    if args["extra_esptool_args"]["chip"] != CHIP:
        raise ReleaseError(f"neocekavany cip, ma byt {CHIP}")
    if args["flash_settings"]["flash_size"] != FLASH_SIZE:
        raise ReleaseError(f"neocekavana velikost flash, ma byt {FLASH_SIZE}")
    parts, files = [], {}
    for role, key, name, offset in PARTS:
        if int(args[key]["offset"], 0) != offset:
            raise ReleaseError(f"{name}: neocekavany offset")
        data = read(os.path.join(build, args[key]["file"]))
        files[name] = data
        parts.append({"role": role, "file": name, "offset": offset,
                      "size": len(data), "sha256": hashlib.sha256(data).hexdigest()})
    return parts, files


def languages():
    """Languages in the firmware, for the choice in the web installer."""
    try:
        catalogs = i18n.read_catalogs(i18n.extract(i18n.read_sources()))
    except i18n.I18nError as e:
        raise ReleaseError(f"preklady: {e}") from None
    return [{"code": "en", "name": "English"}] + [{"code": c.code, "name": c.name} for c in catalogs]


def check_image(path, version):
    r = subprocess.run([sys.executable, os.path.join(TOOLS, "check-image.py"), path,
                        "--version", version, "--board", BOARD], capture_output=True, text=True)
    if r.returncode != 0:
        raise ReleaseError(r.stderr.strip() or "check-image.py selhal")


def write_zip(path, files):
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        for name, data in files.items():
            info = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            z.writestr(info, data)


def scan(folder, forbidden):
    """Hleda v tom, co se opravdu zverejni: v obsahu archivu i v souborech vedle."""
    contents = []
    for name in sorted(os.listdir(folder)):
        path = os.path.join(folder, name)
        if name.endswith(".zip"):
            with zipfile.ZipFile(path) as z:
                contents += [(n, z.read(n)) for n in z.namelist()]
        else:
            contents.append((name, read(path)))
    for name, data in contents:
        low = data.lower()
        if any(s in low for s in forbidden):
            raise ReleaseError(f"nalezen zakazany retezec v {name}")


def make_release(a, folder):
    if not re.fullmatch(r"[0-9a-f]{40}", a.commit):
        raise ReleaseError("commit musi mit 40 hexadecimalnich znaku")
    datetime.date.fromisoformat(a.released)
    if a.public_list_only and a.version != DRY_RUN_VERSION:
        raise ReleaseError(f"--public-list-only is only allowed for version {DRY_RUN_VERSION}")
    forbidden = forbidden_strings(a.public_list_only)
    parts, files = load_parts(a.build)
    check_layout(parts, files["partition-table.bin"])
    for name in ("bootloader.bin", "app.bin"):
        check_header(name, files[name])
    texts = {LICENSE: read(os.path.join(TOOLS, "..", LICENSE)), NOTICES: read(a.notices)}
    files.update(texts)   # podminky dovoluji sirit binarky jen s temito texty

    app = os.path.join(folder, "app.bin")
    with open(app, "wb") as f:
        f.write(files["app.bin"])
    check_image(app, a.version)
    os.remove(app)

    write_zip(os.path.join(folder, BOARD + ".zip"), files)
    for name, data in texts.items():
        with open(os.path.join(folder, name), "wb") as f:
            f.write(data)
    catalog = {
        "schema": 1, "version": a.version, "commit": a.commit, "released": a.released,
        "boards": [{"id": BOARD, "chip": CHIP_NAME, "flashSize": FLASH_SIZE,
                    "nvs": {"offset": NVS_OFFSET, "size": NVS_SIZE},
                    "language": {"offset": LANG_OFFSET, "size": LANG_SIZE,
                                 "languages": languages()},
                    "parts": parts}],
    }
    with open(os.path.join(folder, "release.json"), "w", encoding="utf-8") as f:
        json.dump(catalog, f, indent=2)
        f.write("\n")
    scan(folder, forbidden)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("build", "version", "commit", "released", "notices", "out"):
        p.add_argument("--" + name, required=True)
    p.add_argument("--public-list-only", action="store_true")
    a = p.parse_args()
    out = os.path.abspath(a.out)
    folder = None
    try:
        if os.path.exists(out):
            raise ReleaseError(f"vystup {a.out} uz existuje")
        folder = tempfile.mkdtemp(prefix=".release-", dir=os.path.dirname(out))
        make_release(a, folder)
        os.chmod(folder, 0o755)
        os.rename(folder, out)
    except (ReleaseError, OSError, ValueError, KeyError, struct.error) as e:
        reason = str(e) if isinstance(e, ReleaseError) else f"{type(e).__name__}: {e}"
        print(f"make-release: {reason}", file=sys.stderr)
        if folder is not None:
            shutil.rmtree(folder, ignore_errors=True)
        return 1
    note = " (public list only)" if a.public_list_only else ""
    print(f"make-release: OK {a.version} {BOARD}{note}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
