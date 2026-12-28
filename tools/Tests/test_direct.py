# SPDX-License-Identifier: GPL-3.0-only
import io
import unittest
from dac_tools import Playback, AndroidCheck, DirectCheck, FormatSweep, ResetCheck, records, FIELDS


def report(i, bits=24, rate=96000, **fields):
    row = dict.fromkeys(FIELDS, 0)
    row.update(iteration=i, uptime_ms=i*1000, state="RUN", pcm_bits=bits,
               i2s_rate=rate, uart_tx_drops=0, direct=3, direct_run=0,
               checked=(i+1)*rate, nonzero=i+1, mismatch_l=0, mismatch_r=0)
    row["usb_rx_bytes/s"] = rate * bits // 4
    row.update(fields)
    return row


class PerformanceTests(unittest.TestCase):
    def run_log(self, windows, uart=False, legacy=False, events=None):
        test = Playback(len(windows)-1, uart)
        data = []
        for i, peak in enumerate(windows):
            if events:
                data.extend(events.get(i, ()))
            row = report(i, direct=0, max_irq_us=550, dma_late=0, dsp_config_swaps=max(i-1,0)*7)
            rate = row.pop("i2s_rate")
            row.pop("iteration")
            data.append(f"iteration={i} " + " ".join(f"{k}={v}" for k,v in row.items()))
            if not legacy:
                data[-1] += " perf_v=1"
            if peak is not None:
                data.append(f"perf=1 cpu0=12 cpu1={50+i*10} temp_centi=-150 irq_window_us={peak} "
                            f"irq_sum_us={peak*1000} irq_count=2000 clips={i*3} bands=10")
            data.append(f"i2s_rate={rate}")
        port = io.BytesIO(("\r\n".join(data)+"\r\n").encode())
        port.in_waiting = 19
        stream = records(port, io.StringIO())
        for i in range(len(windows)):
            self.assertEqual(test.update(next(stream)), i == len(windows)-1)
        return test.summary()

    def test_same_format_reopen(self):
        sequence = ["USB set_interface itf=1 alt=0 pcm_bits=0",
                    "USB rate SET accepted=96000",
                    "USB set_interface itf=1 alt=1 pcm_bits=24"]
        res = self.run_log([120,120,120], events={0: sequence, 1: sequence*2})
        self.assertTrue(res.startswith("REVIEW"))
        self.assertIn("USB control changes in 1 interval", res)
        self.assertEqual(res.count("alt=0"), 2)
        self.assertIn("By uptime 1000 ms", res)
        self.assertNotIn("PCM verification restarted", res)
        self.assertTrue(self.run_log([120,120], events={0: sequence}).startswith("PASS"))

    def test_ignore_unrelated_interface_and_clock_queries(self):
        events = {1: ["USB set_interface itf=10 alt=0", "USB rate GET_RANGE values=44100,48000"]}
        self.assertTrue(self.run_log([120,120], events=events).startswith("PASS"))

    def test_pcm_reset_distinct_from_usb_events(self):
        test = Playback(1)
        test.update(report(1))
        test.update(report(2,direct_run=1))
        self.assertTrue(test.summary().startswith("REVIEW"))
        self.assertIn("PCM verification restarted", test.summary())
        self.assertNotIn("USB control changes", test.summary())

    def test_audio_errors_have_priority(self):
        test = Playback(1)
        test.update(report(1))
        test.update(report(2, underruns=1, usb_events=("USB suspend",)))
        self.assertTrue(test.summary().startswith("FAIL"))
        self.assertIn("USB suspend", test.summary())

    def test_baseline_excluded(self):
        for uart in (False, True):
            result = self.run_log([550, 300, 400], uart)
            self.assertTrue(result.startswith("PASS"))
            for field in ("Core 1 avg/peak 65.0% / 70%", "mean 175.0 us", "peak 400 us",
                          "100.0 us (20.0%)", "samples: 6", "-1.5", "3.5/s avg", "bands=10",
                          "No swaps (n=1) | Core 1 avg 60.0%",
                          "With swaps (n=1) | Core 1 avg 70.0%"):
                self.assertIn(field, result)

    def test_old_peak_does_not_hide_new_overrun(self):
        self.assertTrue(self.run_log([550, 500]).startswith("REVIEW"))

    def test_missing_and_legacy(self):
        self.assertTrue(self.run_log([550, None, 300]).startswith("REVIEW"))
        self.assertTrue(self.run_log([None, None]).startswith("REVIEW"))
        old = self.run_log([None, None], legacy=True)
        self.assertTrue(old.startswith("PASS"))
        self.assertIn("unavailable", old)


class AndroidTests(unittest.TestCase):
    def test_android(self):
        for fields, verdict in [({}, "PASS"), ({"dma_late": 1}, "FAIL"),
                                ({"uart_tx_drops": 1}, "REVIEW"), ({"max_irq_us": 511}, "REVIEW")]:
            check = AndroidCheck()
            for i in range(31):
                row = report(i, dma_late=0, direct=0)
                if i >= 10:
                    row.update(fields)
                self.assertEqual(check.update(row), i == 30)
            self.assertTrue(check.summary().startswith(verdict))

    def test_wrong_format_or_firmware(self):
        for row in (report(1, rate=48000, dma_late=0), report(1, bits=16, dma_late=0), report(1), report(1, dma_late=0, direct=3)):
            check = AndroidCheck()
            self.assertTrue(check.update(row))
            self.assertTrue(check.summary().startswith("INCOMPLETE"))


class ResetTests(unittest.TestCase):
    def setUp(self):
        self.test = ResetCheck()
        for i in range(10, 13):
            self.test.update(report(i, dma_blocks="2000/s"))
        self.assertEqual(self.test.armed, 12000)
        self.test.disconnected()

    def test_reopen_without_reset(self):
        for i in range(14, 22):
            self.assertFalse(self.test.update(report(i, dma_blocks="2000/s")))
        self.assertFalse(self.test.rebooted)
        self.test.deadline = 0
        self.assertTrue(self.test.expired())
        self.assertIn("No confirmed reboot", self.test.summary())

    def test_recovery(self):
        for i in range(2, 8):
            self.assertEqual(self.test.update(report(i, dma_blocks="2000/s")), i == 7)
        self.assertTrue(self.test.summary().startswith("PASS"))

    def test_diagnostic_states(self):
        for i, (key, value, expected) in enumerate([
                ("usb_rx_bytes/s", 0, "No USB audio"),
                ("dma_blocks", "0/s", "no DMA"),
                ("state", "PREFILL", "buffer fill"),
                ("nonzero", 0, "non-silent")], 2):
            row = report(i, dma_blocks="2000/s")
            row[key] = value
            self.assertFalse(self.test.update(row))
            self.assertIn(expected, self.test.status)
        self.test.deadline = 0
        self.assertTrue(self.test.expired())
        self.assertTrue(self.test.summary().startswith("INCOMPLETE"))

    def test_late_block(self):
        for i in range(2, 8):
            self.test.update(report(i, dma_blocks="2000/s", dma_late=1))
        self.assertTrue(self.test.summary().startswith("REVIEW"))


class DirectTests(unittest.TestCase):
    def test_serial_and_timed(self):
        for uart in (True, False):
            test = DirectCheck(uart)
            for i in range(11):
                row = report(i)
                text = ""
                for prefix in ("iteration", "uart_tx_drops", "direct", "cdc_rx_lines", "usb_rx_bytes/s", "i2s_rate"):
                    keys = [prefix]
                    if prefix == "iteration":
                        keys += ["uptime_ms"]
                    if prefix == "direct":
                        keys += ["direct_run", "checked", "nonzero", "mismatch_l", "mismatch_r"]
                    if prefix == "i2s_rate":
                        keys += ["dma_late", "dsp_config_swaps", "state", "pcm_bits", "max_irq_us", "txstall", "underruns"]
                    if prefix == "usb_rx_bytes/s":
                        keys += ["usb_gaps_over_2ms", "usb_gap_max_us", "feedback_ppm", "overruns",
                                 "usb_unexpected_pkt_sizes", "cdc_tx_queue_drops"]
                    text += " ".join(f"{k}={row.get(k,0)}" for k in keys)+"\r\n"
                port = io.BytesIO(text.encode())
                port.in_waiting = len(text)
                self.assertEqual(test.update(next(records(port, io.StringIO()))), i==10)
            self.assertTrue(test.summary().startswith("PASS"))
            self.assertEqual(test.frames,960000)

    def test_reload_deadline(self):
        for uart in (True, False):
            test = DirectCheck(uart)
            scan = FormatSweep(uart)
            for i in range(11):
                row = report(i, dma_late=3+(i>=6), max_irq_us=372, dsp_config_swaps=8+i)
                if i <= 6:
                    self.assertEqual(test.update(row), i == 6)
                scan.update(row)
            self.assertEqual(scan.events, 1)
            result = test.summary()
            self.assertTrue(result.startswith("FAIL"))
            self.assertIn("dma_late=1", result)
            self.assertIn("audio_headroom_us=128.0", result)
            self.assertIn("dsp_config_swaps=6", result)

    def test_failures(self):
        for fault in (dict(direct=0),dict(direct_run=1),dict(checked=1),dict(underruns=1),
                      dict(mismatch_l=1),dict(mismatch_r=1),dict(usb_gaps_over_2ms=1)):
            test = DirectCheck()
            test.update(report(0))
            for i in range(1,12):
                if test.update(report(i,**fault)):
                    break
            self.assertFalse(test.summary().startswith("PASS"))
            if any(k.startswith("mismatch") for k in fault):
                self.assertTrue(test.summary().startswith("FAIL"))
        test = DirectCheck()
        for i in range(11):
            test.update(report(i,nonzero=0))
        self.assertTrue(test.summary().startswith("INCOMPLETE"))

    def test_dsp_window(self):
        for uart in (False, True):
            for changes in (0, 71000):
                test = DirectCheck(uart)
                for i in range(11):
                    row = report(i, direct=0, dsp_compare="1",
                                 mismatch_l=1300+i*changes, mismatch_r=600+i*changes)
                    self.assertEqual(test.update(row), i == 10)
                result = test.summary()
                self.assertTrue(result.startswith(("FAIL" if changes else "PASS")+" | DSP PCM equality"))
                self.assertIn("96 frames", result)
                self.assertEqual((test.left,test.right), (changes*10,changes*10))
        test = DirectCheck()
        self.assertTrue(test.update(report(0, direct=0, checked=0)))
        self.assertIn("updated UF2",test.summary())
        test = DirectCheck()
        self.assertFalse(test.update(report(0, direct=0, dsp_compare=1)))
        self.assertTrue(test.update(report(1, direct=3)))
        self.assertTrue(test.summary().startswith("INCOMPLETE"))

    def test_playlist(self):
        test = FormatSweep(direct=True)
        for n,(bits,rate) in enumerate(test.formats):
            for i in range(11):
                done = test.update(report(n*11+i,bits,rate,direct_run=n,checked=(i+1)*rate))
        self.assertTrue(done)
        self.assertTrue(test.summary().startswith("PASS"))
        test = FormatSweep(direct=True)
        for i in range(15):
            test.update(report(i,checked=0))
        self.assertEqual(max(test.best.values()),0)
        self.assertTrue(test.update(report(15,mismatch_r=1)))
        self.assertTrue(test.summary().startswith("FAIL"))


if __name__ == "__main__":
    unittest.main()
