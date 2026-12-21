@python -u -x "%~f0" %* & exit /b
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


def records(port, log):
    """Group each full iteration. Never splice fields across dropped reports."""
    row = {}
    pending = b""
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
            if line.startswith("iteration="):
                row = {}
            if not line.startswith(("iteration=", "cdc_rx_lines=", "usb_rx_bytes/s=", "i2s_rate=")):
                continue
            row.update(re.findall(r"([\w/]+)=([^\s]+)", line))
            if line.startswith("i2s_rate="):
                try:
                    yield {**row, **{k: int(row[k]) for k in FIELDS}}
                except (KeyError, ValueError):
                    pass
                row = {}


class Playback:
    def __init__(self, goal):
        self.goal = goal
        self.last = None
        self.elapsed = self.gaps = self.peak_gap = self.peak_feedback = 0
        self.counts = dict.fromkeys(COUNTERS, 0)
        self.reason = ""

    def update(self, row):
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
                or any(row[k] < self.last[k] for k in COUNTERS)):
            self.reason = "Missing reports or board reset"
            return True
        self.counts = {k: row[k] - self.first[k] for k in COUNTERS}
        self.gaps += row["usb_gaps_over_2ms"]
        self.peak_gap = max(self.peak_gap, row["usb_gap_max_us"])
        self.peak_feedback = max(self.peak_feedback, abs(row["feedback_ppm"]))
        self.last = row
        if not running or fmt != self.fmt:
            self.reason = "Playback stopped or format changed"
            return True
        self.elapsed = row["iteration"] - self.first["iteration"]
        return self.elapsed >= self.goal

    def summary(self):
        if self.last is None:
            return "INCOMPLETE - " + (self.reason or "No active playback detected")
        bits, rate = self.fmt
        audio_errors = sum(self.counts[k] for k in COUNTERS[:-1])
        budget = 48000000 / rate  # 48 stereo frames per DMA block
        peak = self.last["max_irq_us"]
        new_peak_over_budget = peak > self.first["max_irq_us"] and peak >= budget
        verdict = ("FAIL" if audio_errors else "INCOMPLETE" if self.reason or self.elapsed < self.goal
                   else "REVIEW" if self.gaps or self.counts["cdc_tx_queue_drops"] or new_peak_over_budget
                   else "PASS")
        return "\n".join([
            f"{verdict} | {bits}-bit / {rate} Hz | {self.elapsed}/{self.goal} s | fw={self.first.get('fw','?')}",
            "New events: " + "  ".join(f"{k}={v}" for k, v in self.counts.items()),
            f"USB gaps >2 ms: {self.gaps} | longest gap: {self.peak_gap} us | max absolute feedback: {self.peak_feedback} ppm",
            f"IRQ peak since boot: {self.first['max_irq_us']} -> {peak} us | block budget: {budget:.1f} us",
            self.reason
        ]).rstrip()


def monitor(test, log):
    import serial
    from serial.tools import list_ports
    previous = None
    while True:
        ports = [p.device for p in list_ports.comports() if (p.vid, p.pid) == DAC_ID]
        status = "Waiting for DAC..." if not ports else "Connect only one matching DAC."
        if len(ports) == 1:
            port = serial.Serial(port=None, baudrate=115200, timeout=0.25)
            port.port = ports[0]
            try:
                with port:
                    print(f"Connected to {port.port}.")
                    previous = None
                    # The DAC queues old boot reports while the console is closed.
                    fresh = time.monotonic() + 1.5
                    if test:
                        print("Waiting for fresh playback reports. Start music and keep the format fixed.")
                    for row in records(port, log):
                        if time.monotonic() < fresh:
                            continue
                        if test.update(row):
                            return
                        if test.last:
                            bits, rate = test.fmt
                            print(f"\r{test.elapsed:4}/{test.goal}s  {bits}-bit {rate} Hz  "
                                  f"{row['usb_rx_bytes/s']} B/s  Events: {sum(test.counts.values())}  "
                                  f"USB gaps: {test.gaps}   ", end="", flush=True)
            except (serial.SerialException, TimeoutError) as exc:
                if test and test.last:
                    test.reason = f"Connection lost: {exc}"
                    return
                status = f"Port unavailable, retrying. {exc}"
        if status != previous:
            print(status)
            previous = status
        time.sleep(0.5)


def main():
    parser = argparse.ArgumentParser(description="Pico HPDP DAC playback check")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--seconds", type=int)
    mode.add_argument("--raw", action="store_true")
    args = parser.parse_args()
    interactive = not args.raw and args.seconds is None
    print("Pico HPDP DAC  |  USB playback check  |  Ctrl+C stops")
    try:
        if interactive:
            print("  1   Five-minute test (default)\n  2   Quick 30-second test\n  3   30-minute test\n  4   Live raw logs with reconnect")
            while True:
                choice = input("Choose 1-4 [1]: ").strip() or "1"
                if choice in ("1", "2", "3", "4"):
                    break
            args.raw = choice == "4"
            args.seconds = {"1": 300, "2": 30, "3": 1800}.get(choice)
        if args.raw:
            monitor(None, None)
            return
        if args.seconds < 1:
            parser.error("Use a positive number of seconds")
        test = Playback(args.seconds)
        folder = Path(__file__).absolute().parent / "DAC Reports"
        folder.mkdir(exist_ok=True)
        path = folder / datetime.now().strftime("DAC-%Y%m%d-%H%M%S-%f.txt")
        with path.open("x", encoding="utf-8", buffering=1) as log:
            print(f"Report: {path}")
            print("Raw DAC logs including startup history. Test summary at end.", file=log)
            try:
                monitor(test, log)
            except KeyboardInterrupt:
                test.reason = "Stopped by user"
            summary = test.summary()
            print("\n\n" + summary)
            print("\n" + summary, file=log)
    except ImportError:
        print("Install pySerial with: python -m pip install pyserial")
    except OSError as exc:
        print(f"Could not complete the check: {exc}")
    except KeyboardInterrupt:
        print("\nStopped.")
    if interactive:
        input("\nPress Enter to close.")


if __name__ == "__main__":
    main()
