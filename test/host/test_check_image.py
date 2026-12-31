#!/usr/bin/env python3
"""Test tools/check-image.py: verze a oznaceni desky v obrazu aplikace."""
import hashlib
import os
import struct
import subprocess
import sys
import tempfile
import unittest

TOOL = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "check-image.py")
BOARD = "waveshare-esp32-s3-lcd-1.54"


def image(version="1.2.3", board=BOARD, app_magic=0xABCD5432, go_magic=0x4F474B49, layout=1,
          digest=1):
    app = struct.pack("<I12x32s", app_magic, version.encode()).ljust(256, b"\0")
    desc = struct.pack("<II32s24x", go_magic, layout, board.encode())
    header = b"\xe9".ljust(23, b"\0") + bytes([digest]) + b"\0" * 8
    body = header + app + desc + b"\xff" * 64
    return body + hashlib.sha256(body).digest()


def check(data, version="1.2.3", board=BOARD):
    with tempfile.TemporaryDirectory() as d:
        path = os.path.join(d, "app.bin")
        with open(path, "wb") as f:
            f.write(data)
        return subprocess.run([sys.executable, TOOL, path, "--version", version, "--board", board],
                              capture_output=True, text=True)


class CheckImage(unittest.TestCase):
    def rejects(self, result, reason):
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn(reason, result.stderr)

    def test_matching_image_passes(self):
        result = check(image())
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_other_version(self):
        self.rejects(check(image(version="1.2.4")), "verze")

    def test_other_board(self):
        self.rejects(check(image(board="eink")), "deska")

    def test_missing_board_mark(self):
        self.rejects(check(image(go_magic=0)), "oznaceni desky")

    def test_unknown_layout(self):
        self.rejects(check(image(layout=2)), "oznaceni desky")

    def test_not_an_app(self):
        self.rejects(check(image(app_magic=0)), "esp_app_desc")

    def test_short_file(self):
        self.rejects(check(image()[:351]), "kratky")

    def test_truncated(self):
        self.rejects(check(image()[:-16]), "poskozeny")

    def test_flipped_byte(self):
        data = bytearray(image())
        data[400] ^= 1
        self.rejects(check(bytes(data)), "poskozeny")

    def test_no_digest(self):
        self.rejects(check(image(digest=0)), "poskozeny")


if __name__ == "__main__":
    unittest.main()
