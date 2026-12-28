# SPDX-License-Identifier: GPL-3.0-only
import struct
import unittest
from ab_install import Link, MAGIC, package, crc32


class Loader:
    def __init__(self, wrong=False):
        self.wrong = wrong
        self.image = bytearray()
        self.commands = []

    def write(self, report):
        self.request = report[1:]
        return len(report)

    def read(self, size, timeout):
        reply = bytearray(size)
        reply[:3] = self.request[:3]
        cmd = reply[1]
        self.commands.append(cmd)
        if cmd == 1:
            reply[8:16] = MAGIC
            reply[16] = 2
        elif cmd == 3:
            self.image.extend(self.request[8:8+self.request[3]])
            struct.pack_into("<I", reply, 4, len(self.image)+self.wrong)
        return reply


class InstallTest(unittest.TestCase):
    def setUp(self):
        self.image = bytes(range(256))*60
        header = struct.pack("<8sII12s", MAGIC, len(self.image), crc32(self.image), b"0123456")
        self.raw = header + struct.pack("<I", crc32(header)) + self.image

    def test_upload(self):
        dev = Loader()
        Link(dev).install(self.raw, 2)
        self.assertEqual(dev.image, self.image)
        self.assertEqual(dev.commands.count(4), 1)
        self.assertEqual(dev.commands[-1], 4)

    def test_bad_offset(self):
        dev = Loader(True)
        with self.assertRaises(OSError):
            Link(dev).install(self.raw, 2)
        self.assertNotIn(4, dev.commands)

    def test_bad_file(self):
        for i in (0, 20, 31, 32, -1):
            bad = bytearray(self.raw)
            bad[i] ^= 1
            with self.assertRaises(ValueError):
                package(bytes(bad))
