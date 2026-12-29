# SPDX-License-Identifier: GPL-3.0-only
import unittest
from unittest.mock import Mock, patch
import preset_roundtrip as rt


class ProbeTests(unittest.TestCase):
    def setUp(self):
        self.base = (6, (bytes(16),) * 18, b"settings", (b"band",) * 10)
        self.token = b"Probe-1234"
        self.names = rt.change_name(self.base[1], 17, self.token)
        self.probe = (17, self.names, b"test", self.base[3])
        self.link = Mock()
        self.link.query.side_effect = lambda op, data, **kw: bytes(8) + self.names[data[0]]

    def test_occupied_or_changed(self):
        other = (6, rt.change_name(self.base[1], 17, b"Music"), *self.base[2:])
        for previous in (self.base, other):
            with patch.object(rt, "snapshot", return_value=other), self.assertRaises(ValueError):
                rt.save_probe(self.link, self.base, 17, self.token, -171, previous)
        self.link.query.assert_not_called()

    @patch.object(rt, "settled")
    @patch.object(rt, "action")
    def test_unrecognized_probe(self, action, settled):
        with patch.object(rt, "load", return_value=self.probe), self.assertRaises(ValueError):
            rt.restore(self.link, self.base, 17, self.token, [])
        action.assert_not_called()

    @patch.object(rt, "settled")
    @patch.object(rt, "action")
    def test_cleanup(self, action, settled):
        recalled = (6, self.names, *self.base[2:])
        with patch.object(rt, "load", side_effect=[self.probe, recalled]), patch.object(
                rt, "snapshot", side_effect=[recalled, self.base]):
            rt.restore(self.link, self.base, 17, self.token, [self.probe])
        action.assert_called_once_with(self.link, 0x14, 17)
