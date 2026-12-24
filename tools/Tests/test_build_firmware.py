# SPDX-License-Identifier: GPL-3.0-only
import hashlib
import io
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import build_firmware as fw


def block(addr=0x10000000, number=0, total=1, family=0xE48BFF59, flags=0x2000):
    header = struct.pack("<8I", 0x0A324655, 0x9E5D5157, flags, addr,
                         256, number, total, family)
    return header + bytes(476) + struct.pack("<I", 0x0AB16F30)


class Response(io.BytesIO):
    @property
    def headers(self):
        return {"Content-Length": str(len(self.getvalue()))}


class BuilderTests(unittest.TestCase):
    def test_image_layout(self):
        fw.validate_uf2(block())
        fw.validate_uf2(block(0x10FEFF00, family=0xE48BFF57, flags=0xA000, total=2) + block())
        for data in (b"", block()[:-1], block(family=0xE48BFF56), block(total=2),
                     block(number=1), block(0x10FF0000), block() + block()):
            with self.assertRaises(ValueError):
                fw.validate_uf2(data)

    def test_verify_before_extraction_and_reuse_cache(self):
        data = io.BytesIO()
        with zipfile.ZipFile(data, "w") as archive:
            archive.writestr("tools/bin/tool.exe", b"test")
        digest = hashlib.sha256(data.getvalue()).hexdigest()
        entry = ("unused", "bin/tool.exe", "https://example.invalid/test.zip", digest)
        with tempfile.TemporaryDirectory() as root, patch.dict(fw.PACKAGES, {"test": entry}):
            cache = Path(root)
            with patch("urllib.request.urlopen", return_value=Response(b"bad")):
                with self.assertRaisesRegex(ValueError, "checksum"):
                    fw.install("test", cache)
            self.assertFalse(list(cache.iterdir()))
            with patch("urllib.request.urlopen", return_value=Response(data.getvalue())) as url:
                folder = fw.install("test", cache)
                self.assertEqual(folder, fw.install("test", cache))
                url.assert_called_once()
                self.assertEqual((folder / entry[1]).read_bytes(), b"test")

    def test_failed_build_preserves_previous_image(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            target = root / "previous.uf2"
            target.write_bytes(b"previous")
            paths = dict.fromkeys(fw.PACKAGES, root)
            with patch.object(fw, "OUTPUT", target), patch.object(fw, "BUILD", root):
                with patch("subprocess.run", side_effect=subprocess.CalledProcessError(1, "cmake")):
                    with self.assertRaises(subprocess.CalledProcessError):
                        fw.build(paths, io.StringIO())
                (root / "pico_hpdp_dac.uf2").write_bytes(b"truncated")
                with patch("subprocess.run"):
                    with self.assertRaises(ValueError):
                        fw.build(paths, io.StringIO())
                self.assertEqual(target.read_bytes(), b"previous")


if __name__ == "__main__":
    unittest.main()
