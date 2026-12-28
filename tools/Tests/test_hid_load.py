# SPDX-License-Identifier: GPL-3.0-only
import struct
import unittest
from unittest.mock import Mock, patch
from hid_load import read, sample


class HidLoadTest(unittest.TestCase):
    def setUp(self):
        self.info = bytearray(64)
        self.info[34] = 1
        self.status = bytearray(64)
        self.status[4:6] = bytes([12,29])
        struct.pack_into("<I", self.status, 8, 88200)
        self.status[14] = 24
        self.status[21] = 1
        struct.pack_into("<III", self.status, 22, 167, 294080, 1838)
        self.link = Mock()
        self.link.query.side_effect = lambda op, app: self.info if op == 1 else self.status

    @patch("hid_load.time.sleep")
    def test_log_modes(self, sleep):
        for mask, label in enumerate(("off", "USB", "UART", "both")):
            self.info[35] = mask
            report = sample(self.link, 2)
            self.assertIn("logs " + label, report)
            self.assertIn("160.0 us, peak 167 us", report)

    def test_missing_data(self):
        for index in (14,21,34):
            data = self.info if index == 34 else self.status
            old = data[index]
            data[index] = 0
            with self.assertRaises(ValueError):
                read(self.link)
            data[index] = old

    @patch("hid_load.time.sleep")
    def test_change(self, sleep):
        def toggle(delay):
            self.info[35] ^= 1
        sleep.side_effect = toggle
        with self.assertRaisesRegex(ValueError, "changed"):
            sample(self.link, 2)
