#!/usr/bin/env python3
"""Slozi a zkontroluje soubory vydani z hotoveho buildu (idf.py build).

Vystup: <deska>.zip, release.json a texty licenci. Pri chybe konec 1, duvod na
stderr a zadny vystup. Zakazane retezce: tools/forbidden.txt a promenna prostredi
FORBIDDEN_STRINGS (jeden na radek); nalezeny retezec se nikdy nevypisuje.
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

TOOLS = os.path.dirname(os.path.abspath(__file__))
BOARD = "waveshare-esp32-s3-lcd-1.54"
CHIP, CHIP_NAME, FLASH_SIZE = "esp32s3", "ESP32-S3", "16MB"
NVS_OFFSET, NVS_SIZE = 0x9000, 0x6000   # od prvniho vydani zavazne
SECTOR = 4096                           # zapis maze cele sektory
FORBIDDEN_MIN = 4
PARTS = (  # role v katalogu, klic ve flasher_args.json, soubor v archivu
    ("bootloader", "bootloader", "bootloader.bin"),
    ("partitions", "partition-table", "partition-table.bin"),
    ("app", "app", "app.bin"),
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


def forbidden_strings():
    with open(os.path.join(TOOLS, "forbidden.txt"), encoding="ascii") as f:
        repo = [s.strip() for s in f if s.strip() and not s.startswith("#")]
    extra = [s.strip() for s in os.environ.get("FORBIDDEN_STRINGS", "").splitlines() if s.strip()]
    if not repo or not extra:
        raise ReleaseError("seznam zakazanych retezcu chybi nebo je prazdny")
    if any(len(s) < FORBIDDEN_MIN for s in repo + extra):
        raise ReleaseError("zakazany retezec je prilis kratky")
    return [s.lower().encode("utf-8") for s in repo + extra]


def partitions(raw):
    """(typ, podtyp, offset, velikost) z binarni tabulky oddilu."""
    rows = []
    for pos in range(0, len(raw) - 31, 32):
        magic, kind, sub, offset, size, _, _ = struct.unpack_from("<HBBII16sI", raw, pos)
        if magic != 0x50AA:
            break
        rows.append((kind, sub, offset, size))
    return rows


def check_layout(parts, table):
    rows = partitions(table)
    if [r[2:] for r in rows if r[:2] == (1, 2)] != [(NVS_OFFSET, NVS_SIZE)]:
        raise ReleaseError("oddil NVS neni na zavaznem miste")
    app = next(p for p in parts if p["role"] == "app")
    slot = [r[3] for r in rows if r[0] == 0 and r[2] == app["offset"]]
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
    for role, key, name in PARTS:
        data = read(os.path.join(build, args[key]["file"]))
        files[name] = data
        parts.append({"role": role, "file": name, "offset": int(args[key]["offset"], 0),
                      "size": len(data), "sha256": hashlib.sha256(data).hexdigest()})
    return parts, files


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
    forbidden = forbidden_strings()
    parts, files = load_parts(a.build)
    check_layout(parts, files["partition-table.bin"])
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
                    "nvs": {"offset": NVS_OFFSET, "size": NVS_SIZE}, "parts": parts}],
    }
    with open(os.path.join(folder, "release.json"), "w", encoding="utf-8") as f:
        json.dump(catalog, f, indent=2)
        f.write("\n")
    scan(folder, forbidden)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("build", "version", "commit", "released", "notices", "out"):
        p.add_argument("--" + name, required=True)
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
    print(f"make-release: OK {a.version} {BOARD}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
