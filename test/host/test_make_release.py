#!/usr/bin/env python3
"""Test tools/make-release.py nad umelym adresarem buildu."""
import hashlib
import json
import os
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
TOOL = os.path.join(ROOT, "tools", "make-release.py")
BOARD = "waveshare-esp32-s3-lcd-1.54"
COMMIT = "0123456789abcdef0123456789abcdef01234567"
SECRET = "Tajny-Server.example"


def seal(body):
    return body + hashlib.sha256(body).digest()


def header(chip=9, flash=4):
    return (b"\xe9\x01\x02" + bytes([flash << 4 | 0xF]) + b"\0" * 8
            + struct.pack("<H", chip)).ljust(23, b"\0") + b"\x01" + b"\0" * 8


def boot_image(size=256, **kw):
    return seal(header(**kw).ljust(size - 32, b"\0"))


def app_image(version="1.2.3", extra=b"", **kw):
    app = struct.pack("<I12x32s", 0xABCD5432, version.encode()).ljust(256, b"\0")
    desc = struct.pack("<II32s24x", 0x4F474B49, 1, BOARD.encode())
    return seal(header(**kw) + app + desc + b"\xff" * 64 + extra)


def table(nvs=0x9000, nvs_size=0x6000, factory=0x300000, size=0xC00, app_sub=0,
          lang=0x310000, lang_size=0x1000):
    rows = [(1, 2, nvs, nvs_size, b"nvs"), (1, 1, 0xF000, 0x1000, b"phy_init"),
            (0, app_sub, 0x10000, factory, b"factory")]
    if lang is not None:
        rows.append((1, 0x40, lang, lang_size, b"lang"))
    raw = b"".join(struct.pack("<HBBII16sI", 0x50AA, *row, 0) for row in rows)
    raw += b"\xeb\xeb" + b"\xff" * 14 + hashlib.md5(raw).digest()
    return raw.ljust(size, b"\xff")


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def make_build(tmp, app=None, parts=None, boot=None, chip="esp32s3", flash="16MB",
               boot_at="0x0"):
    build = os.path.join(tmp, "build")
    write(os.path.join(build, "bootloader", "bootloader.bin"),
          boot_image() if boot is None else boot)
    write(os.path.join(build, "partition_table", "partition-table.bin"),
          table() if parts is None else parts)
    write(os.path.join(build, "ai-noter-device.bin"), app_image() if app is None else app)
    args = {
        "flash_settings": {"flash_size": flash},
        "bootloader": {"offset": boot_at, "file": "bootloader/bootloader.bin"},
        "partition-table": {"offset": "0x8000", "file": "partition_table/partition-table.bin"},
        "app": {"offset": "0x10000", "file": "ai-noter-device.bin"},
        "extra_esptool_args": {"chip": chip},
    }
    write(os.path.join(build, "flasher_args.json"), json.dumps(args).encode())
    write(os.path.join(tmp, "notices.txt"), b"licence knihoven\n")


class MakeRelease(unittest.TestCase):
    def setUp(self):
        holder = tempfile.TemporaryDirectory()
        self.addCleanup(holder.cleanup)
        self.tmp = holder.name
        self.out = os.path.join(self.tmp, "out")

    def run_tool(self, forbidden=SECRET, commit=COMMIT, version="1.2.3", flags=(), **changes):
        make_build(self.tmp, **changes)
        env = {k: v for k, v in os.environ.items() if k != "FORBIDDEN_STRINGS"}
        if forbidden is not None:
            env["FORBIDDEN_STRINGS"] = forbidden
        return subprocess.run(
            [sys.executable, TOOL, "--build", os.path.join(self.tmp, "build"),
             "--version", version, "--commit", commit, "--released", "2027-01-15",
             "--notices", os.path.join(self.tmp, "notices.txt"), "--out", self.out, *flags],
            capture_output=True, text=True, env=env)

    def rejects(self, result, reason):
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn(reason, result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertEqual([n for n in os.listdir(self.tmp) if n not in ("build", "notices.txt")], [])

    def test_release_files(self):
        result = self.run_tool()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(sorted(os.listdir(self.out)),
                         ["FIRMWARE-LICENSE.txt", "THIRD-PARTY-NOTICES.txt", "release.json",
                          BOARD + ".zip"])
        with zipfile.ZipFile(os.path.join(self.out, BOARD + ".zip")) as z:
            self.assertEqual(sorted(z.namelist()),
                             ["FIRMWARE-LICENSE.txt", "THIRD-PARTY-NOTICES.txt", "app.bin",
                              "bootloader.bin", "partition-table.bin"])

    def test_catalog_matches_archive(self):
        self.assertEqual(self.run_tool().returncode, 0)
        with open(os.path.join(self.out, "release.json"), encoding="utf-8") as f:
            catalog = json.load(f)
        self.assertEqual({k: catalog[k] for k in ("schema", "version", "commit", "released")},
                         {"schema": 1, "version": "1.2.3", "commit": COMMIT,
                          "released": "2027-01-15"})
        self.assertEqual(len(catalog["boards"]), 1)
        board = catalog["boards"][0]
        self.assertEqual((board["id"], board["chip"], board["flashSize"], board["nvs"]),
                         (BOARD, "ESP32-S3", "16MB", {"offset": 36864, "size": 24576}))
        self.assertEqual([(p["role"], p["file"], p["offset"]) for p in board["parts"]],
                         [("bootloader", "bootloader.bin", 0),
                          ("partitions", "partition-table.bin", 32768), ("app", "app.bin", 65536)])
        with zipfile.ZipFile(os.path.join(self.out, BOARD + ".zip")) as z:
            for part in board["parts"]:
                data = z.read(part["file"])
                self.assertEqual((part["size"], part["sha256"]),
                                 (len(data), hashlib.sha256(data).hexdigest()))

    def test_sector_rounding_hits_nvs(self):
        self.rejects(self.run_tool(parts=table(size=0x1001)), "NVS")

    def test_parts_overlap(self):
        self.rejects(self.run_tool(boot=boot_image(0x8001)), "prekryva")

    def test_app_too_big(self):
        self.rejects(self.run_tool(parts=table(factory=0x100)), "nevejde")

    def test_moved_nvs(self):
        self.rejects(self.run_tool(parts=table(nvs=0xA000)), "NVS")

    def test_resized_nvs(self):
        self.rejects(self.run_tool(parts=table(nvs_size=0x5000)), "NVS")

    def test_language_partition(self):
        for change in ({"lang": None}, {"lang": 0x320000}, {"lang_size": 0x2000}):
            self.rejects(self.run_tool(parts=table(**change)), "LANG")

    def test_catalog_languages(self):
        self.assertEqual(self.run_tool().returncode, 0)
        with open(os.path.join(self.out, "release.json"), encoding="utf-8") as f:
            language = json.load(f)["boards"][0]["language"]
        self.assertEqual((language["offset"], language["size"]), (0x310000, 0x1000))
        self.assertEqual(language["languages"][0], {"code": "en", "name": "English"})
        self.assertIn({"code": "cs", "name": "\u010ce\u0161tina"}, language["languages"])

    def test_table_without_partitions(self):
        self.rejects(self.run_tool(parts=b"\xff" * 0xC00), "tabulka oddilu")

    def test_damaged_table(self):
        raw = bytearray(table())
        raw[80] ^= 1    # priznaky druheho oddilu: rozvrzeni sedi, soucet ne
        self.rejects(self.run_tool(parts=bytes(raw)), "tabulka oddilu")

    def test_app_slot_is_factory(self):
        self.rejects(self.run_tool(parts=table(app_sub=0x10)), "nevejde")

    def test_moved_bootloader(self):
        self.rejects(self.run_tool(boot_at="0x1000"), "offset")

    def test_damaged_bootloader(self):
        raw = bytearray(boot_image())
        raw[100] ^= 1
        self.rejects(self.run_tool(boot=bytes(raw)), "bootloader.bin")
        self.rejects(self.run_tool(boot=boot_image()[:-16]), "bootloader.bin")

    def test_image_for_other_chip_or_flash(self):
        self.rejects(self.run_tool(boot=boot_image(chip=0)), "bootloader.bin")
        self.rejects(self.run_tool(boot=boot_image(flash=3)), "bootloader.bin")
        self.rejects(self.run_tool(app=app_image(chip=0)), "app.bin")

    def test_empty_part(self):
        self.rejects(self.run_tool(boot=b""), "prazdny")

    def test_other_chip_or_flash(self):
        self.rejects(self.run_tool(chip="esp32c3"), "cip")
        self.rejects(self.run_tool(flash="8MB"), "flash")

    def test_wrong_version(self):
        self.rejects(self.run_tool(app=app_image("1.2.4")), "verze")

    def test_bad_commit(self):
        self.rejects(self.run_tool(commit="abc123"), "commit")

    def test_known_password(self):
        self.rejects(self.run_tool(app=app_image(extra=b"noter1234")), "app.bin")

    def test_forbidden_is_not_printed(self):
        result = self.run_tool(app=app_image(extra=b"https://TAJNY-server.EXAMPLE/x"))
        self.rejects(result, "nalezen zakazany retezec v app.bin")
        self.assertNotIn("tajny", (result.stdout + result.stderr).lower())

    def test_missing_extra_list(self):
        for value in (None, "", "\n \n"):
            self.rejects(self.run_tool(forbidden=value), "seznam")

    def test_short_forbidden(self):
        result = self.run_tool(forbidden=SECRET + "\nq7")
        self.rejects(result, "kratky")
        self.assertNotIn("q7", result.stdout + result.stderr)

    def dry_run(self, extra=b"", **changes):
        """Pull request from a fork: no secret list, version 0.0.0."""
        return self.run_tool(**{"forbidden": "", "version": "0.0.0",
                                "flags": ["--public-list-only"],
                                "app": app_image("0.0.0", extra=extra), **changes})

    def test_public_list_only(self):
        result = self.dry_run()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("public list only", result.stdout)

    def test_public_list_only_still_scans(self):
        self.rejects(self.dry_run(extra=b"noter1234"), "nalezen zakazany retezec v app.bin")

    def test_public_list_only_not_for_release(self):
        for forbidden in ("", SECRET):
            self.rejects(self.dry_run(version="1.2.3", app=app_image(), forbidden=forbidden),
                         "0.0.0")

    def test_dry_run_version_alone_needs_extra_list(self):
        self.rejects(self.dry_run(flags=[]), "seznam")


if __name__ == "__main__":
    unittest.main()
