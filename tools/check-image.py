#!/usr/bin/env python3
"""Overi celistvost, verzi a oznaceni desky v obrazu aplikace (build/ai-noter-device.bin).

Pevne offsety: esp_app_desc_t na 32, go_board_desc_t (main/board_desc.h) na 288.
Konec 0 = sedi, 1 = nesedi (duvod na stderr).
"""
import argparse
import hashlib
import struct
import sys

HASH_FLAG_OFFSET = 23   # hash_appended: posledni 32 B je SHA-256 vseho pred nimi
HASH_SIZE = 32
APP_DESC_OFFSET = 32
APP_DESC_MAGIC = 0xABCD5432
VERSION_OFFSET = 48
BOARD_OFFSET = 288
BOARD_MAGIC = 0x4F474B49
BOARD_LAYOUT = 1
MIN_SIZE = BOARD_OFFSET + 64


def text(raw):
    return raw.split(b"\0", 1)[0].decode("ascii", "replace")


def problem(data, version, board):
    if len(data) < MIN_SIZE:
        return "soubor je prilis kratky"
    if struct.unpack_from("<I", data, APP_DESC_OFFSET)[0] != APP_DESC_MAGIC:
        return "chybi esp_app_desc - neni to obraz aplikace"
    if struct.unpack_from("<II", data, BOARD_OFFSET) != (BOARD_MAGIC, BOARD_LAYOUT):
        return "chybi oznaceni desky (go_board_desc)"
    found = text(data[VERSION_OFFSET:VERSION_OFFSET + 32])
    if found != version:
        return f"verze v obrazu je '{found}', cekana '{version}'"
    found = text(data[BOARD_OFFSET + 8:BOARD_OFFSET + 40])
    if found != board:
        return f"deska v obrazu je '{found}', cekana '{board}'"
    if (data[HASH_FLAG_OFFSET] != 1
            or hashlib.sha256(data[:-HASH_SIZE]).digest() != data[-HASH_SIZE:]):
        return "obraz je poskozeny nebo neuplny"
    return None


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("image")
    p.add_argument("--version", required=True)
    p.add_argument("--board", required=True)
    a = p.parse_args()
    with open(a.image, "rb") as f:
        reason = problem(f.read(), a.version, a.board)
    if reason:
        print(f"check-image: {reason}", file=sys.stderr)
        return 1
    print(f"check-image: OK {a.version} {a.board}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
