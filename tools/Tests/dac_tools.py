# SPDX-License-Identifier: GPL-3.0-only
# Windows launcher above. Python -x skips the first line.
import argparse
from datetime import datetime
from pathlib import Path
import re
import time

DAC_ID = (0xCAFE, 0xDACC)
COUNTERS = ("underruns", "overruns", "txstall", "usb_unexpected_pkt_sizes", "cdc_tx_queue_drops")
FIELDS = ("iteration", "uptime_ms", "pcm_bits", "usb_rx_bytes/s", "i2s_rate",
          "usb_gaps_over_2ms", "usb_gap_max_us", "max_irq_us", "feedback_ppm") + COUNTERS


PERF_FIELDS = ("cpu0", "cpu1", "temp_centi", "irq_window_us", "irq_sum_us", "irq_count", "clips")


def records(port, log):
    """Group each full iteration. Never splice fields across dropped reports."""
    row = {}
    pending = b""
    usb_events = []
    last_data = time.monotonic()
    while True:
        data = port.read(port.in_waiting or 1)
        if not data:
            if time.monotonic() - last_data > 5:
                raise TimeoutError("No data for five seconds")
            continue
        last_data = time.monotonic()
        pending += data
        while b"\n" in pending:
            raw, pending = pending.split(b"\n", 1)
            line = raw.decode(errors="replace").rstrip("\r")
            if log is None:
                print(line)
                continue
            print(line, file=log)
            # Changes can occur between two reports with identical formats.
            # Keep them across the iteration header, until the next complete row.
            if line.startswith(("USB set_interface itf=1 ", "USB rate SET accepted=",
                                "USB mount", "USB unmount", "USB suspend", "USB resume")):
                if len(usb_events) < 32:
                    usb_events.append(line)
                elif len(usb_events) == 32:
                    usb_events.append("additional USB events omitted")
            if line.startswith("iteration="):
                row = {}
            if not line.startswith(("iteration=", "perf=", "uart_tx_drops=", "cdc_rx_lines=", "direct=", "usb_rx_bytes/s=", "i2s_rate=")):
                continue
            row.update(re.findall(r"([\w/]+)=([^\s]+)", line))
            if line.startswith("i2s_rate="):
                try:
                    if row.get("perf") == "1":
                        try:
                            row.update({k: int(row[k]) for k in PERF_FIELDS})
                        except (ValueError, KeyError):
                            row["perf"] = "invalid"
                    if "uart_tx_drops" in row:
                        row["uart_tx_drops"] = int(row["uart_tx_drops"])
                    for key in ("dma_late", "dsp_config_swaps", "direct", "direct_run", "checked", "nonzero", "mismatch_l", "mismatch_r"):
                        if key in row:
                            row[key] = int(row[key])
                    complete = {**row, **{k: int(row[k]) for k in FIELDS}}
                    if usb_events:
                        complete["usb_events"] = tuple(usb_events)
                        usb_events.clear()
                    yield complete
                except (KeyError, ValueError):
                    pass
                row = {}


class Playback:
    def __init__(self, goal, uart=False):
        self.goal = goal
        self.last = None
        self.elapsed = self.gaps = self.peak_gap = self.peak_feedback = 0
        self.drop_field = "uart_tx_drops" if uart else "cdc_tx_queue_drops"
        self.counters = COUNTERS[:-1] + (self.drop_field,)
        self.counts = dict.fromkeys(self.counters, 0)
        self.reason = ""
        self.samples = []
        self.usb_changes = []
        self.pcm_restarts = 0

    def update(self, row):
        if self.drop_field not in row:
            self.reason = "Missing UART diagnostics. Flash Pico HPDP DAC.uf2."
            return True
        fmt = (row["pcm_bits"], row["i2s_rate"])
        running = (row.get("state") == "RUN" and fmt[0] in (16, 24)
                   and row["usb_rx_bytes/s"] > 0)
        if self.last is None:
            if not running:
                return False
            self.fmt = fmt
            self.first = self.last = row
            return False
        dt = row["uptime_ms"] - self.last["uptime_ms"]
        if (row["iteration"] != self.last["iteration"] + 1 or not 500 <= dt <= 1500
                or any(row[k] < self.last[k] for k in self.counters)):
            self.reason = "Missing reports or board reset"
            return True
        if "dma_late" in self.first and ("dma_late" not in row or
                row["dma_late"] < self.last["dma_late"]):
            self.reason = "DMA diagnostics missing or reset"
            return True
        self.counts = {k: row[k] - self.first[k] for k in self.counters}
        self.gaps += row["usb_gaps_over_2ms"]
        self.peak_gap = max(self.peak_gap, row["usb_gap_max_us"])
        self.peak_feedback = max(self.peak_feedback, abs(row["feedback_ppm"]))
        if row.get("usb_events"):
            self.usb_changes.append((row["uptime_ms"], row["usb_events"]))
        if "direct_run" in row and "direct_run" in self.last and row["direct_run"] != self.last["direct_run"]:
            self.pcm_restarts += 1
        self.last = row
        if not running or fmt != self.fmt:
            self.reason = "Playback stopped or format changed"
            return True
        # First row is a baseline. Its IRQ and load window precedes the test.
        if row.get("perf") == "1" and row["irq_count"] > 0:
            self.samples.append(row)
        self.elapsed = row["iteration"] - self.first["iteration"]
        return self.elapsed >= self.goal

    def stream_notes(self):
        notes = []
        if self.usb_changes:
            notes.append(f"USB control changes in {len(self.usb_changes)} interval(s)")
        if self.pcm_restarts:
            notes.append(f"PCM verification restarted in {self.pcm_restarts} interval(s)")
        return notes

    def performance(self, budget):
        rows = self.samples
        if not rows:
            if "perf_v" in self.first:
                return "Missing valid timing windows. Check firmware and log drops."
            return "Run telemetry unavailable. Use firmware with perf=1 for CPU and IRQ windows."
        def avg_peak(key):
            values = [r[key] for r in rows]
            return f"{sum(values)/len(values):.1f}% / {max(values)}%"
        peak = max(r["irq_window_us"] for r in rows)
        mean = sum(r["irq_sum_us"] for r in rows) / sum(r["irq_count"] for r in rows)
        temp = [r["temp_centi"]/100 for r in rows]
        lines = [
            f"Measured windows: {len(rows)}/{self.elapsed} | Core 0 avg/peak {avg_peak('cpu0')} | Core 1 avg/peak {avg_peak('cpu1')}",
            f"Run IRQ mean {mean:.1f} us | peak {peak} us | headroom {budget-peak:.1f} us ({100*(1-peak/budget):.1f}%)",
            f"Chip temperature (estimate): {min(temp):.1f} to {max(temp):.1f} C",
        ]
        if self.first.get("perf") == self.last.get("perf") == "1":
            clips = (self.last["clips"] - self.first["clips"]) & 0xffffffff
            lines.append(f"PCM24 clamped channel samples: {clips}")
        if self.first.get("dsp_config_swaps") is not None and len(rows) == self.elapsed:
            counts = [r.get("dsp_config_swaps") for r in [self.first, *rows]]
            if None not in counts:
                changes = [(b-a) & 0xffffffff for a, b in zip(counts, counts[1:])]
                lines.append(f"DSP updates: {sum(changes)/len(rows):.1f}/s avg, {max(changes)}/s peak, {sum(bool(n) for n in changes)} active intervals")
                for editing, label in ((False, "No swaps"), (True, "With swaps")):
                    group = [r for r, n in zip(rows, changes) if bool(n) == editing]
                    if group:
                        load = sum(r["cpu1"] for r in group) / len(group)
                        worst = max(r["irq_window_us"] for r in group)
                        lines.append(f"{label} (n={len(group)}) | Core 1 avg {load:.1f}% | IRQ peak {worst} us")
        settings = []
        for key in ("preset_id", "direct", "eq", "bands", "preamp_tenths_db", "bass_steps",
                    "crossfeed", "width", "balance", "limiter"):
            values = {r.get(key) for r in [self.first, *rows]}
            if values != {None}:
                value = next(iter(values)) if len(values) == 1 else "varies"
                settings.append(f"{key}={value}")
        if settings:
            lines.append("DSP snapshots " + " ".join(settings))
        return "\n".join(lines)

    def summary(self):
        if self.last is None:
            return "INCOMPLETE - " + (self.reason or "No active playback detected")
        bits, rate = self.fmt
        audio_errors = sum(self.counts[k] for k in COUNTERS[:-1])
        if "dma_late" in self.first:
            late = self.last["dma_late"] - self.first["dma_late"]
            audio_errors += late
        budget = 48000000 / rate  # 48 stereo frames per DMA block
        peak = self.last["max_irq_us"]
        new_peak_over_budget = peak > self.first["max_irq_us"] and peak >= budget
        run_over_budget = any(r["irq_window_us"] >= budget for r in self.samples)
        partial = ("perf_v" in self.first or "perf" in self.first or "perf" in self.last or bool(self.samples)) and len(self.samples) != self.elapsed
        verdict = ("FAIL" if audio_errors else "INCOMPLETE" if self.reason or self.elapsed < self.goal
                   else "REVIEW" if self.gaps or self.counts[self.drop_field] or new_peak_over_budget or run_over_budget or partial or self.stream_notes()
                   else "PASS")
        timing = f"irq_peak_us={peak}  audio_headroom_us={budget-peak:.1f} (boot estimate)"
        if "dma_late" in self.first:
            timing += f"  dma_late={late}"
        else:
            timing += "  dma_late=unavailable"
        if "dsp_config_swaps" in self.first and "dsp_config_swaps" in self.last:
            timing += f"  dsp_config_swaps={self.last['dsp_config_swaps']-self.first['dsp_config_swaps']}"
        return "\n".join([
            f"{verdict} | {bits}-bit / {rate} Hz | {self.elapsed}/{self.goal} s | fw={self.first.get('fw','?')}",
            "New events: " + "  ".join(f"{k}={v}" for k, v in self.counts.items()),
            f"USB gaps >2 ms: {self.gaps} | longest gap: {self.peak_gap} us | max absolute feedback: {self.peak_feedback} ppm",
            f"IRQ peak since boot: {self.first['max_irq_us']} -> {peak} us | block budget: {budget:.1f} us",
            *self.stream_notes(),
            *(f"By uptime {ms} ms | " + " -> ".join(events)
              for ms, events in self.usb_changes[:8]),
            timing, self.performance(budget), self.reason
        ]).rstrip()


class AndroidCheck(Playback):
    """Short V1 UART regression at a fixed USB format."""
    def __init__(self):
        super().__init__(30, uart=True)

    def update(self, row):
        done = super().update(row)
        if self.last and self.fmt != (24, 96000):
            self.reason = "Expected 24-bit / 96000 Hz. Check the player, track and USB output."
            return True
        if self.last and "dma_late" not in row:
            self.reason = "Missing DMA deadline counter. Check firmware version."
            return True
        if self.last and row.get("direct") != 0:
            self.reason = "DSP test requires Direct Mode off throughout playback."
            return True
        if self.elapsed == 5:
            print("\nLock the phone now. Keep music playing until the result.")
        return done

    def summary(self):
        result = super().summary()
        if not self.samples and self.last and self.last["max_irq_us"] >= 500 and result.startswith("PASS"):
            result = "REVIEW" + result[4:] + "\nIRQ peak since boot reached the 500 us budget."
        return result + "\nConfirm phone lock and uninterrupted sound separately."


class DirectCheck(Playback):
    """Measure a single uninterrupted interval. Counters cover whole DMA blocks."""
    def __init__(self, uart=False):
        super().__init__(10, uart)
        self.frames = self.signal = self.left = self.right = 0
        self.mode = None

    def update(self, row):
        try:
            run, mode, checked, signal, left, right = (
                int(row[k]) for k in ("direct_run", "direct", "checked", "nonzero", "mismatch_l", "mismatch_r"))
        except (KeyError, ValueError):
            self.reason = "Missing Direct diagnostics. Check the firmware and serial log."
            return True
        if self.last is None:
            if mode == 0 and str(row.get("dsp_compare")) != "1":
                self.reason = "DSP comparison needs the updated UF2. Flash it or enable Direct Mode."
                return True
            if mode not in (0, 3) or not checked or row.get("state") != "RUN":
                if not getattr(self, "prompted", False):
                    print("Waiting for steady playback in either mode...")
                    self.prompted = True
                return False
            self.mode = mode
            self.run = run
            self.start = checked, signal
            self.baseline = (left, right)
            print("Direct Mode: expecting exact samples." if mode == 3 else
                  "DSP active: checking PCM equality after lookahead alignment.")
        elif "dma_late" in self.first and row.get("dma_late", 0) > self.first["dma_late"]:
            super().update(row)
            self.reason = "DMA reload deadline missed"
            return True
        elif mode != self.mode or run != self.run:
            self.reason = "Mode changed or continuous stream ended"
            return True
        elif checked <= self.start[0] + self.frames or signal < self.start[1] + self.signal:
            self.reason = "Verification counters stalled or reset"
            return True
        done = super().update(row)
        if not self.last:
            return done
        self.frames = checked - self.start[0]
        self.signal = signal - self.start[1]
        if self.mode == 3:
            # Include earlier faults in this uninterrupted Direct run.
            self.left, self.right = left, right
            if left or right:
                self.reason = "DMA mismatch since start of Direct run"
                return True
        else:
            # Prior DSP edits must not contaminate a new comparison.
            dl, dr = left - self.baseline[0], right - self.baseline[1]
            if not (self.left <= dl <= self.frames and self.right <= dr <= self.frames):
                self.reason = "Invalid DSP comparison counters"
                return True
            self.left, self.right = dl, dr
        if done and not self.reason:
            if not self.signal:
                self.reason = "Only silence checked. Play a non-silent track."
            elif self.frames < self.fmt[1] * self.goal * 0.98:
                self.reason = "Insufficient verified frames for the reported format"
        return done

    def summary(self):
        result = super().summary()
        if self.mode is None:
            return result
        dsp = self.mode == 0
        label = "DSP PCM equality" if dsp else "Direct Mode PCM equality"
        changed = self.left or self.right
        if changed and (not dsp or result.startswith("PASS")):
            result = "FAIL" + result[result.find(" "):]
        result = result.replace(" | ", f" | {label} | ", 1)
        window = "during test" if dsp else "since run started"
        if dsp:
            result += (f"\nDSP reference delay: {self.fmt[1] // 1000} frames."
                       + (" PCM differs as expected with active processing." if changed else
                          " No difference detected. For a negative control set preamp to -6 dB."))
        return (result + f"\nUSB PCM to DMA | {self.frames} frames | {self.signal} non-silent"
                f"\nMismatch {window}: L={self.left} R={self.right}"
                "\nExcludes fades. Does not test host processing or physical I2S output.")


class FormatSweep:
    """Observe output formats, without assuming the phone honors WAV headers."""
    formats = [(bits, rate) for bits in (16, 24) for rate in (44100, 48000, 88200, 96000)]
    goal = 10

    def __init__(self, uart=False, direct=False):
        self.direct = direct
        self.mismatch = False
        self.drop_field = "uart_tx_drops" if uart else "cdc_tx_queue_drops"
        self.fields = COUNTERS[:-1] + (self.drop_field,)
        self.last = self.current = None
        self.started_ms = self.last_audio_ms = None
        self.run = self.events = self.gaps = self.drops = self.missing = 0
        self.best = dict.fromkeys(self.formats, 0)
        self.reason = ""

    def update(self, row):
        if self.drop_field not in row:
            self.reason = "Missing UART diagnostics. Flash Pico HPDP DAC.uf2."
            return True
        if self.direct:
            if any(key not in row for key in ("direct", "direct_run", "checked", "nonzero", "mismatch_l", "mismatch_r")):
                self.reason = "Missing Direct Mode diagnostics."
                return True
            if row["direct"] == 3 and (row["mismatch_l"] or row["mismatch_r"]):
                self.reason = f"DMA mismatch: L={row['mismatch_l']} R={row['mismatch_r']}"
                self.mismatch = True
                return True
            if row["direct"] != 3:
                if self.last is not None:
                    self.reason = "Direct Mode disabled during scan."
                    return True
                return False
        prev, self.last = self.last, row
        fmt = (row["pcm_bits"], row["i2s_rate"])
        if row.get("state") != "RUN" or fmt not in self.best or not row["usb_rx_bytes/s"]:
            fmt = None
        if fmt:
            if self.started_ms is None:
                self.started_ms = row["uptime_ms"]
            self.last_audio_ms = row["uptime_ms"]
        if prev:
            dt = row["uptime_ms"] - prev["uptime_ms"]
            if dt <= 0 or any(row[k] < prev[k] for k in self.fields):
                self.reason = "Board reset or counters restarted."
                return True
            missed = row["iteration"] != prev["iteration"] + 1 or not 500 <= dt <= 1500
            self.missing += int(missed)
            errors = sum(row[k]-prev[k] for k in COUNTERS[:-1])
            if "dma_late" in prev:
                if "dma_late" not in row or row["dma_late"] < prev["dma_late"]:
                    self.reason = "DMA diagnostics missing or reset"
                    return True
                errors += row["dma_late"] - prev["dma_late"]
            self.events += errors
            self.gaps += row["usb_gaps_over_2ms"]
            self.drops += row[self.drop_field] - prev[self.drop_field]
            if fmt:
                expected = fmt[0] // 8 * 2 * fmt[1]
                clean = (not missed and not errors and not row["usb_gaps_over_2ms"]
                         and abs(row["usb_rx_bytes/s"] - expected) <= expected * 0.02)
                if self.direct:
                    verified = row["checked"] - prev["checked"]
                    clean = (clean and row["direct_run"] == prev["direct_run"]
                             and abs(verified - fmt[1]) <= fmt[1] * 0.02
                             and row["nonzero"] > prev["nonzero"])
                self.run = self.run + 1 if clean and fmt == self.current else 0
                self.best[fmt] = max(self.best[fmt], self.run)
        if fmt != self.current:
            self.run = 0
            if fmt:
                print(f"\nUSB stream: {fmt[0]}-bit / {fmt[1]} Hz")
        self.current = fmt
        if self.run == self.goal:
            print("  10 clean seconds recorded")
        return (min(self.best.values()) >= self.goal or
                (self.started_ms is not None and (row["uptime_ms"] - self.started_ms >= 300000
                                                 or row["uptime_ms"] - self.last_audio_ms >= 10000)))

    def summary(self):
        verdict = ("FAIL" if self.events or self.mismatch else "INCOMPLETE" if self.reason or min(self.best.values()) < self.goal
                   else "REVIEW" if self.gaps or self.drops or self.missing else "PASS")
        scope = ("Direct Mode coverage: USB PCM to DMA, excluding fades, host mixer and physical I2S"
                 if self.direct else "USB format coverage (source file and bit accuracy unverified)")
        lines = [f"{verdict} | {scope}"]
        for (bits, rate), seconds in self.best.items():
            result = "OK" if seconds >= self.goal else "UNVERIFIED"
            lines.append(f"{bits}-bit / {rate:5} Hz   {result:10}   longest clean run {seconds}s")
        lines.append(f"Audio events: {self.events}  USB gaps: {self.gaps}  Log drops: {self.drops}  Missing intervals: {self.missing}")
        if self.reason:
            lines.append(self.reason)
        return "\n".join(lines)


class ResetCheck:
    """Follow a Windows USB reset using independent boot and audio evidence."""
    def __init__(self):
        self.last = self.armed = self.deadline = None
        self.rebooted = False
        self.clean = 0
        self.reason = ""
        self.status = "Waiting for playback"
        self.issues = set()

    def expired(self):
        if self.deadline is None or time.monotonic() < self.deadline:
            return False
        self.reason = ("No confirmed reboot. " if not self.rebooted else "Recovery timed out. ") + self.status
        return True

    def disconnected(self):
        self.clean = 0
        self.last = None
        self.status = "Waiting for the USB console to return"

    def update(self, row):
        prev, self.last = self.last, row
        uptime = row["uptime_ms"]
        if self.armed is not None and not self.rebooted:
            # A reopened COM port alone is not a reboot.
            if uptime >= self.armed:
                self.armed = uptime
                self.status = "Waiting for board reset"
                return False
            self.rebooted = True
            self.deadline = time.monotonic() + 30
            self.clean = 0
            prev = None
            print("Board reboot confirmed. Keep the player running and listen for sound.")
        elif self.rebooted and prev and uptime < prev["uptime_ms"]:
            self.reason = "Another reset occurred during recovery"
            return True

        if self.rebooted:
            if prev and row["iteration"] != prev["iteration"] + 1:
                self.issues.add("missing reports")
            for key in COUNTERS + ("dma_late",):
                if row.get(key, 0):
                    self.issues.add(key)
            if row.get("direct") == 3 and (row.get("mismatch_l") or row.get("mismatch_r")):
                self.issues.add("Direct PCM mismatch")
            if row["usb_gaps_over_2ms"]:
                self.issues.add("USB gaps")
        if not row["usb_rx_bytes/s"]:
            self.status = "No USB audio bytes. Check the Windows output and player."
        elif not re.fullmatch(r"[1-9][0-9]*/s", str(row.get("dma_blocks", ""))):
            self.status = "USB audio arriving but no DMA blocks reported"
        elif row.get("state") != "RUN":
            self.status = "USB audio arriving but firmware is waiting for buffer fill"
        elif not prev or row["iteration"] != prev["iteration"] + 1 or (
                row.get("direct_run") != prev.get("direct_run") or
                row.get("checked", 0) <= prev.get("checked", 0)):
            self.status = "Waiting for continuous PCM verification"
        elif row.get("nonzero", 0) <= prev.get("nonzero", 0):
            self.status = "DMA running but no new non-silent USB reference samples"
        else:
            self.clean += 1
            self.status = "PCM advancing"
            if self.rebooted:
                return self.clean >= 5
            if self.clean >= 2 and uptime >= 10000:
                self.armed = uptime
                self.deadline = time.monotonic() + 60
                print("Press the board RESET button once now. Leave USB connected.")
            return False
        self.clean = 0
        return False

    def summary(self):
        if self.reason or not self.rebooted or self.clean < 5:
            return "INCOMPLETE | Reset recovery | " + (self.reason or self.status)
        verdict = "REVIEW" if self.issues else "PASS"
        notes = " | Check " + ", ".join(sorted(self.issues)) if self.issues else ""
        return (f"{verdict} | Reset recovery | USB, DMA and PCM counters resumed for 5 intervals{notes}\n"
                "Confirm audible output separately. Report any manual player or device changes.")


def monitor(test, log, uart=None):
    import serial
    from serial.tools import list_ports
    previous = None
    reset = isinstance(test, ResetCheck)
    while True:
        if reset and test.expired():
            return
        ports = [uart] if uart else [p.device for p in list_ports.comports() if (p.vid, p.pid) == DAC_ID]
        status = "Waiting for DAC..." if not ports else "Connect only one matching DAC."
        if len(ports) == 1:
            port = serial.Serial(port=None, baudrate=115200, timeout=0.25)
            if uart:
                port.dtr = port.rts = False
            port.port = ports[0]
            try:
                with port:
                    print(f"Connected to {port.port}.")
                    print("If logs stay silent, enable the matching output in OLED Menu > Debug.")
                    previous = None
                    # The DAC queues old boot reports while the console is closed.
                    fresh = time.monotonic() + 1.5
                    if reset:
                        print(f"Connected to {port.port}", file=log)
                        if test.armed is None:
                            print("Play music at low volume. Wait for the RESET prompt.")
                    elif isinstance(test, FormatSweep):
                        print("Start the eight WAV files in order. Ctrl+C ends the scan and saves partial coverage.")
                    elif test:
                        print("Waiting for fresh playback reports. Start music and keep the format fixed.")
                    for row in records(port, log):
                        if reset and test.expired():
                            return
                        if time.monotonic() < fresh:
                            continue
                        if test.update(row):
                            return
                        if reset:
                            print(f"{row['uptime_ms']//1000}s since boot | {test.status}")
                        if test.last and isinstance(test, Playback):
                            bits, rate = test.fmt
                            perf = (f"C0 {row['cpu0']:3}% C1 {row['cpu1']:3}% IRQ {row['irq_window_us']:3}us "
                                    if row.get("perf") == "1" and row["irq_count"] else "")
                            print(f"\r{test.elapsed:4}/{test.goal}s  {bits}-bit {rate} Hz  "
                                  f"{row['usb_rx_bytes/s']} B/s  Events: {sum(test.counts.values())}  "
                                  f"USB gaps: {test.gaps}   " + perf +
                                  (f"Checked: {test.frames} frames   " if isinstance(test, DirectCheck) else ""),
                                  end="", flush=True)
            except (serial.SerialException, TimeoutError) as exc:
                if reset:
                    print(f"Console unavailable: {exc}", file=log)
                    test.disconnected()
                elif test and test.last:
                    test.reason = f"Connection lost: {exc}"
                    return
                status = f"Port unavailable, retrying. {exc}"
        if status != previous:
            print(status)
            previous = status
        time.sleep(0.5)


TOOLS = Path(__file__).absolute().parents[1]
REPORTS = TOOLS / "Reports"


def latest_report():
    return max(REPORTS.rglob("*.txt"), key=lambda p: p.stat().st_mtime_ns, default=None)


def report_name(test, stamp, source, summary):
    result = summary.split()[0]
    if isinstance(test, AndroidCheck):
        detail = "Android V1 regression"
    elif isinstance(test, ResetCheck):
        detail = "Reset recovery"
    elif isinstance(test, DirectCheck):
        detail = {0: "DSP comparison", 3: "Direct Mode"}.get(test.mode, "PCM comparison") + (f" - {test.fmt[0]}bit {test.fmt[1]}Hz" if test.last else "")
    elif isinstance(test, FormatSweep):
        detail = "Direct format scan" if test.direct else "Format scan"
    elif test.last is None:
        detail = "No playback"
    else:
        bits, rate = test.fmt
        detail = f"{bits}bit {rate}Hz - {test.elapsed}s"
    return f"{stamp} - {source} - {result} - {detail}.txt"


def adapter_port():
    from serial.tools import list_ports
    for p in list_ports.comports():
        print(f"  {p.device}  {p.description}")
    while True:
        name = input("Adapter COM port (e.g. COM7, Enter to go back): ").strip().upper()
        if not name or re.fullmatch(r"COM[1-9][0-9]*", name):
            return name


def diagnostics(uart, raw, seconds, direct=False, reset=False, android=False):
    if raw:
        monitor(None, None, uart)
        return
    if android:
        print("Use Mornye bit-perfect playback with a 24/96 track already running.")
        print("Direct OFF. Use a saved DSP preset. Keep the same track and format.")
        test = AndroidCheck()
    elif reset:
        test = ResetCheck()
    elif direct and seconds is None:
        print("Lower host volume and enable Direct Mode before starting the playlist.")
        test = FormatSweep(bool(uart), direct=True)
    elif direct:
        print("Play music for 10 seconds. Keep the mode and format fixed.")
        print("DSP with -6 dB preamp: expect PCM equality FAIL. Direct Mode: expect PASS.")
        print("Lower host volume before switching. This test does not change settings.")
        test = DirectCheck(bool(uart))
    else:
        test = FormatSweep(bool(uart)) if seconds is None else Playback(seconds, bool(uart))
    source = "UART" if uart else "USB"
    folder = REPORTS / source
    folder.mkdir(exist_ok=True, parents=True)
    stamp = datetime.now().strftime("%Y-%m-%d %H-%M-%S")
    path = folder / f"{stamp} - {source} - Capture.txt"
    with path.open("x", encoding="utf-8", buffering=1) as log:
        print(f"Recording in {folder}")
        print("Raw DAC logs including startup history. Test summary at end.", file=log)
        try:
            monitor(test, log, uart)
        except KeyboardInterrupt:
            test.reason = "Stopped by user"
        summary = test.summary()
        print("\n\n" + summary)
        print("\n" + summary, file=log)
    target = folder / report_name(test, stamp, source, summary)
    try:
        if not target.exists():
            path = path.rename(target)
    except OSError:
        pass  # The capture already contains the complete report.
    print(f"Report saved to {path}")


def menu():
    import os
    import subprocess
    import sys
    while True:
        print("""
  PICO HPDP DAC  |  TESTS AND TOOLS
  -----------------------------------------
  1   Open web controller

  RUN A TEST
  2   Windows / USB playback and logs
  3   Android / UART playback and logs
  10  DSP benchmark (local web app, Exit closes toolbox)
  13  HID load sample (30 readings, works with logs off)

  FIND FILES
  4   All reports (USB and UART)
  5   Firmware (Windows and Android)
  6   WAV test files and playlist
  7   V1 test checklist
  8   Latest test report

  BUILD
  9   Build standalone firmware (Windows x64)
  11  Build experimental A/B loader and application
  12  Install A/B application via USB HID (automatic loader entry)

  0   Exit
""")
        choice = input("Select [1]: ").strip() or "1"
        if choice == "0":
            return
        try:
            if choice == "10":
                from benchmark import serve
                serve()
                return
            if choice == "1":
                controller = TOOLS / "Controller" / "peq_controller.py"
                subprocess.Popen([sys.executable, str(controller)],
                                 creationflags=subprocess.CREATE_NEW_CONSOLE)
            elif choice == "13":
                subprocess.run([sys.executable, "-u", str(TOOLS / "Tests" / "hid_load.py")])
            elif choice == "12":
                subprocess.run([sys.executable, "-u", str(TOOLS / "Tests" / "ab_install.py"), "--install"])
            elif choice == "11":
                builder = TOOLS / "Tests" / "build_ab.py"
                if subprocess.run([sys.executable, "-u", str(builder)]).returncode == 0:
                    os.startfile(TOOLS / "Firmware" / "AB")
            elif choice == "9":
                builder = TOOLS / "Tests" / "build_firmware.py"
                result = subprocess.run([sys.executable, "-u", str(builder)])
                if result.returncode == 0:
                    os.startfile(TOOLS / "Firmware")
            elif choice == "7":
                os.startfile(TOOLS.parent / "document" / "V1 Test Checklist.txt")
            elif choice == "8":
                report = latest_report()
                if report is None:
                    print("No reports yet. Run test 2 or 3 first.")
                else:
                    os.startfile(report)
            elif choice == "6":
                folder = TOOLS / "Test Audio"
                if (len(list((folder / "Formats").glob("*.wav"))) < 8 or
                    not (folder / "Formats" / "All formats.m3u8").exists() or
                    not (folder / "Repeat - 24bit - 96000Hz.wav").exists()):
                    subprocess.run([sys.executable, str(TOOLS / "Tests" / "make_audio.py")], check=True)
                os.startfile(folder)
            elif choice in ("4", "5"):
                folder = TOOLS / ("Reports" if choice == "4" else "Firmware")
                folder.mkdir(exist_ok=True, parents=True)
                if choice == "5" and not any(folder.glob("*.uf2")):
                    print("No firmware built yet. Choose 9 in the main menu.")
                os.startfile(folder)
            elif choice in ("2", "3"):
                uart = adapter_port() if choice == "3" else None
                if choice == "3" and not uart:
                    continue
                print("\n  ANDROID / UART" if uart else "\n  WINDOWS / USB")
                print("  1   Five minutes\n  2   30 seconds\n  3   30 minutes\n  4   Live raw logs\n  5   Eight-format playlist scan\n  6   PCM equality / DSP or Direct Mode (10 seconds)\n  7   Direct Mode / eight-format playlist")
                if uart:
                    print("  8   Android V1 / 24-bit 96 kHz screen lock (30 seconds)")
                else:
                    print("  8   Reset recovery (USB auto-reconnect)")
                print("  0   Back")
                mode = input("Select [1]: ").strip() or "1"
                if mode == "8":
                    diagnostics(uart, False, None, reset=not uart, android=bool(uart))
                    continue
                if mode not in ("1", "2", "3", "4", "5", "6", "7"):
                    continue
                print("Ctrl+C stops monitoring.")
                diagnostics(uart, mode == "4", {"1": 300, "2": 30, "3": 1800, "6": 10}.get(mode), direct=mode in ("6", "7"))
        except KeyboardInterrupt:
            print("\nStopped.")
        except ImportError:
            print("Install pySerial with: python -m pip install pyserial")
        except (OSError, subprocess.CalledProcessError) as exc:
            print(f"Could not open tool: {exc}")


def main():
    parser = argparse.ArgumentParser(description="Pico HPDP DAC playback check")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--seconds", type=int)
    mode.add_argument("--raw", action="store_true")
    parser.add_argument("--uart", help="USB-UART adapter port, e.g. COM7 (115200 8N1)")
    parser.add_argument("--direct", action="store_true", help="10-second DSP or Direct PCM comparison via USB or --uart")
    args = parser.parse_args()
    if args.uart is not None and not re.fullmatch(r"COM[1-9][0-9]*", args.uart, re.I):
        parser.error("Specify the adapter port, e.g. COM7")
    if args.seconds is not None and args.seconds < 1:
        parser.error("Use a positive number of seconds")
    if args.direct and (args.raw or args.seconds is not None):
        parser.error("--direct uses a fixed 10-second interval")
    if args.direct:
        diagnostics(args.uart, False, 10, direct=True)
    elif not args.raw and args.seconds is None and not args.uart:
        menu()
    else:
        diagnostics(args.uart, args.raw, args.seconds or 300)


if __name__ == "__main__":
    try:
        main()
    except (KeyboardInterrupt, EOFError):
        print("\nStopped.")
    except ImportError:
        raise SystemExit("Install pySerial with: python -m pip install pyserial")
