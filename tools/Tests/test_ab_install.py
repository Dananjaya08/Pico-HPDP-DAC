# SPDX-License-Identifier: GPL-3.0-only
import struct
import unittest
from unittest.mock import Mock, patch
from ab_install import enter_loader, verify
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

    def test_entry(self):
        for flags in (0, 1, 2, 4):
            link = Mock()
            def reply(cmd, data=b"", app=False):
                self.assertTrue(app)
                packet = bytearray(64)
                if cmd == 1:
                    packet[28:34] = struct.pack("<BBI", 1, 1, 42)
                    packet[22] = 18
                elif cmd == 5:
                    packet[18] = flags
                elif cmd == 0x20:
                    self.assertEqual(data, bytes([2])+b"DACUPDATE")
                    packet[4] = 2
                return bytes(packet)
            link.query.side_effect = reply
            if flags:
                with self.assertRaises(ValueError):
                    enter_loader(link, (1,42))
            else:
                enter_loader(link, (1,42))
            self.assertEqual(sum(c.args[0] == 0x20 for c in link.query.call_args_list), int(not flags))

    @patch("ab_install.time.sleep")
    @patch("ab_install.connect")
    @patch("ab_install.Link")
    def test_rollback(self, link, connect, sleep):
        link.return_value.query.return_value = bytes(28)+struct.pack("<BBI",1,1,42)
        verify(1,42)
        for expected in [(0,42),(1,43)]:
            with self.assertRaises(ValueError):
                verify(*expected)

    def test_bad_file(self):
        for i in (0, 20, 31, 32, -1):
            bad = bytearray(self.raw)
            bad[i] ^= 1
            with self.assertRaises(ValueError):
                package(bytes(bad))
