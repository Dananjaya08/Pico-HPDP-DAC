# SPDX-License-Identifier: GPL-3.0-only
"""Windows DSP benchmark. One localhost server, one owner of both USB handles."""
from contextlib import ExitStack
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import secrets
import struct
import sys
import threading
import time

from dac_tools import DAC_ID, REPORTS, Playback, records

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / ".deps"))
FOLDER = REPORTS / "Benchmarks"
BACKUP = FOLDER / "pending-restore.json"
STAGES = ("Direct mode", "DSP baseline", "10-band PEQ", "Bass boost",
          "Stereo width", "Crossfeed", "Balance", "Limiter", "Full DSP",
          "Gain sweep", "Filter changes", "EQ bypass")
FREQ = (3125, 6250, 12500, 25000, 50000, 100000, 200000, 400000, 800000, 1600000)
LONG = (8, 9, 10)
FRESH_SECONDS = 1.5


def plan(short):
    return [(i, (6 if short else 15) * (2 if i in LONG else 1)) for i in range(len(STAGES))]


class Cancelled(Exception):
    pass


def drivers():
    try:
        import hid
        from serial.tools import list_ports
        import serial
    except ImportError as exc:
        raise RuntimeError("Install benchmark drivers using the command in README.md.") from exc
    return hid, list_ports, serial


def devices():
    hid, ports, _ = drivers()
    choices = [d for d in hid.enumerate(*DAC_ID) if d["usage_page"] == 0xff00]
    com = [p.device for p in ports.comports() if (p.vid, p.pid) == DAC_ID]
    if len(choices) != 1 or len(com) != 1:
        raise RuntimeError("Connect one Pico HPDP DAC with both HID and USB serial available.")
    device = choices[0]
    if device["serial_number"] != "PICO-DAC-LOCAL" or "Pico HPDP DAC" not in (device["product_string"] or ""):
        raise RuntimeError("Unexpected device identity. Check the connected DAC.")
    return device, com[0]


class Control:
    def __init__(self, handle):
        self.handle = handle
        self.seq = secrets.randbelow(256)

    def command(self, op, payload=b""):
        self.seq = (self.seq + 1) & 255
        packet = bytes((1, op, self.seq)) + payload
        if self.handle.write(b"\0" + packet.ljust(64, b"\0")) != 65:
            raise OSError("Incomplete HID write")
        end = time.monotonic() + 0.75
        while time.monotonic() < end:
            reply = bytes(self.handle.read(64, 80))
            if len(reply) == 64 and reply[:3] == bytes((1, op | 128, self.seq)):
                if reply[3]:
                    raise OSError(f"DAC rejected command {op:#04x}")
                return reply
        raise OSError(f"No reply to {op:#04x}. Disconnect the PEQ controller and retry.")

    def snapshot(self):
        start = self.command(5)
        if start[21] != 1 or start[20] not in (0, 3) or start[18] & 3:
            raise RuntimeError("Use performance firmware and wait for mode or preset changes to finish.")
        info = self.command(1)
        bands = []
        for i in range(10):
            b = self.command(2, bytes([i]))
            if b[4] != i:
                raise RuntimeError("Unexpected band reply")
            bands.append([struct.unpack_from("<I", b, 15)[0], *struct.unpack_from("<hHBB", b, 9)])
        end = self.command(5)
        if start[17:21] != end[17:21]:
            raise RuntimeError("Settings changed while reading the DAC.")
        return dict(direct=int(start[20] == 3), eq=info[4], width=info[13],
                    feed=info[15], bass=info[17], limiter=info[19], balance=info[21],
                    pre=struct.unpack_from("<h", info, 10)[0], bands=bands)

    def band(self, i, b):
        freq, gain, q, enabled, kind = b
        self.command(3, struct.pack("<BIhHBBBI", i, (freq+50)//100, gain, q, enabled, kind, 1, freq))

    def route(self, direct):
        self.command(13, bytes([direct]))
        end = time.monotonic() + 1.5
        while time.monotonic() < end:
            if self.command(5)[20] == direct * 3:
                return
            time.sleep(.02)
        raise RuntimeError("Direct Mode switch failed to settle.")

    def apply(self, target, check=lambda: None):
        # Only live commands. Attenuate before changing routing and filters.
        self.command(6, struct.pack("<h", -240))
        self.route(target["direct"])
        for i, b in enumerate(target["bands"]):
            check()
            self.band(i, b)
        for op, name in ((4,"eq"), (7,"width"), (8,"feed"), (9,"bass"), (10,"limiter"), (12,"balance")):
            check()
            self.command(op, bytes([target[name]]))
        self.command(6, struct.pack("<h", target["pre"]))
        if self.snapshot() != target:
            raise RuntimeError("Settings readback did not match the requested values.")


def profile(i):
    full = i >= 8
    return dict(direct=int(i == 0), eq=int(i == 2 or full), pre=-120,
                width=150 if i == 4 or full else 100, feed=30 if i == 5 or full else 0,
                bass=12 if i == 3 or full else 0, balance=75 if i == 6 else 100,
                limiter=int(i == 7 or full),
                bands=[[hz, (-200 if j % 2 else 200), 1000, 1, 0] for j,hz in enumerate(FREQ)])


def edit(control, stage, step):
    if stage == 9:
        control.band(4, [FREQ[4], 300 - abs(step % 120 - 60)*10, 1000, 1, 0])
    elif stage == 10:
        control.band(4, [FREQ[4], 200, 1000, 1, (step+1)%7])
    elif stage == 11:
        control.command(4, bytes([step % 2]))


class Reader:
    """Pace edits between serial reads on the same worker. No orphan edit threads."""
    def __init__(self, port, control, check):
        self.port, self.control, self.check = port, control, check
        self.stage = None
        self.deadline = self.next_edit = self.step = 0

    @property
    def in_waiting(self):
        return self.port.in_waiting

    def read(self, n):
        self.check()
        now = time.monotonic()
        if now > self.deadline:
            raise TimeoutError("No complete telemetry. Check the USB connection and firmware.")
        if self.stage is not None and now >= self.next_edit:
            edit(self.control, self.stage, self.step)
            self.step += 1
            self.next_edit = now + {9:.008, 10:.05, 11:.25}[self.stage]
        return self.port.read(n)


def validate(row, previous):
    if row.get("perf") != "1" or not row["irq_count"] or "dma_late" not in row:
        raise RuntimeError("Missing timing data. Use f852694 or later performance firmware.")
    if row["state"] != "RUN" or row["pcm_bits"] != 24 or row["i2s_rate"] != 96000 or not row["usb_rx_bytes/s"]:
        raise RuntimeError("Play continuous 24-bit / 96 kHz audio, then start again.")
    if previous and (row["iteration"] != previous["iteration"]+1 or row["fw"] != previous["fw"]
                     or not 500 <= row["uptime_ms"] - previous["uptime_ms"] <= 1500):
        raise RuntimeError("Missing reports, stale telemetry or board reset.")


def result(test, stage):
    rows = test.samples
    if len(rows) != test.goal:
        raise RuntimeError(test.reason or "Incomplete measurements")
    peak = max(r["irq_window_us"] for r in rows)
    mean = sum(r["irq_sum_us"] for r in rows)/sum(r["irq_count"] for r in rows)
    swaps = (test.last["dsp_config_swaps"] - test.first["dsp_config_swaps"]) & 0xffffffff
    clips = (test.last["clips"] - test.first["clips"]) & 0xffffffff
    verdict = test.summary().split()[0]
    issues = test.stream_notes()
    if clips:
        issues.append("PCM clipping")
    if stage >= 9 and swaps < test.goal:
        issues.append("Insufficient DSP changes")
    if stage < 9 and swaps:
        issues.append("Unexpected DSP changes")
    # Verification counters restart on a fade or stream reopen, even if
    # the host negotiates the same format. Never compare different runs.
    if not test.pcm_restarts and test.last["nonzero"] <= test.first["nonzero"]:
        issues.append("No non-silent PCM verified")
    if stage == 0 and any(r["mismatch_l"] or r["mismatch_r"] for r in rows):
        verdict = "FAIL"
        issues.append("Direct PCM mismatch")
    if issues and verdict == "PASS":
        verdict = "REVIEW"
    return dict(name=STAGES[stage], verdict=verdict, notes=", ".join(issues), swaps=swaps, clips=clips,
                cpu0=round(sum(r["cpu0"] for r in rows)/len(rows),1),
                cpu1=round(sum(r["cpu1"] for r in rows)/len(rows),1),
                mean=round(mean,1), peak=peak, margin=500-peak)


def measure(control, port, short, check, update, log, before_edit):
    reader = Reader(port, control, check)
    stream = records(reader, log)
    prev = None
    results = []
    def sample():
        nonlocal prev
        reader.deadline = time.monotonic()+5
        row = next(stream)
        validate(row, prev)
        prev = row
        update(live=row)
        return row

    # Discard any startup history and establish a fresh baseline.
    reader.deadline = time.monotonic()+6
    fresh = time.monotonic()+FRESH_SECONDS
    while True:
        check()
        row = next(stream)
        if time.monotonic() >= fresh:
            validate(row, None)
            prev = row
            break
    update(live=prev, fw=prev["fw"])
    original = prev
    transition_warnings = []
    before_edit()
    for i, seconds in plan(short):
        check()
        update(stage=i, elapsed=0, message="Applying and verifying settings")
        print(f"\n--- {STAGES[i]} ---", file=log)
        target = profile(i)
        control.apply(target, check)
        # Skip any mixed window, then use the next complete report as baseline.
        settling = sample()
        baseline = sample()
        for window in (settling, baseline):
            if window.get("usb_events"):
                transition_warnings.append(STAGES[i] + " USB control change")
            if window["usb_gaps_over_2ms"] or window["irq_window_us"] >= 500:
                transition_warnings.append(STAGES[i])
        if baseline["direct"] != 3*target["direct"]:
            raise RuntimeError("Unexpected routing during setup.")
        test = Playback(seconds)
        test.update(baseline)
        update(message="Measuring")
        reader.stage = i if i >= 9 else None
        reader.step = reader.next_edit = 0
        while True:
            row = sample()
            if row["direct"] != baseline["direct"] or row["preset_id"] != original["preset_id"]:
                raise RuntimeError("Routing or preset changed during the test.")
            done = test.update(row)
            update(elapsed=test.elapsed)
            if done:
                break
        reader.stage = None
        item = result(test, i)
        if i >= 2:
            item["delta"] = round(item["mean"] - results[1]["mean"], 1)
        print(test.summary(), item["notes"], file=log)
        results.append(item)
        update(results=results.copy())
    # Include any transport faults during stage transitions in the overall verdict.
    faults = [k for k in (*test.counters[:-1], "dma_late") if prev[k] != original[k]]
    if faults:
        return "FAIL", "Counters changed across run: " + ", ".join(faults)
    verdict = max((r["verdict"] for r in results), key=("PASS","REVIEW","FAIL").index)
    if prev[test.drop_field] != original[test.drop_field]:
        transition_warnings.append("log drops")
    if transition_warnings:
        return ("FAIL" if verdict == "FAIL" else "REVIEW"), "Check transitions: " + ", ".join(dict.fromkeys(transition_warnings))
    return verdict, "All stages completed"


class Session:
    def __init__(self):
        self.lock = threading.Lock()
        self.stop = threading.Event()
        self.exiting = threading.Event()
        self.worker = None
        self.state = dict(message="Ready", verdict="", active=False, results=[], live={}, stage=-1,
                          elapsed=0, fw="", restored="", report="", short=False)

    def update(self, **values):
        with self.lock:
            self.state.update(values)

    def view(self):
        with self.lock:
            return dict(self.state, backup=BACKUP.exists(), stages=STAGES,
                        seconds=[n for _,n in plan(self.state["short"])])

    def check(self):
        if self.stop.is_set():
            raise Cancelled

    def start(self, mode):
        with self.lock:
            if self.exiting.is_set() or (self.worker and self.worker.is_alive()):
                return False
            if (mode == "recover") != BACKUP.exists():
                return False
            self.stop.clear()
            self.state.update(active=True, message="Connecting", verdict="", results=[], live={},
                              stage=-1, elapsed=0, fw="", restored="", report="", short=mode=="short")
            self.worker = threading.Thread(target=self.run, args=(mode,))
            self.worker.start()
            return True

    def run(self, mode):
        verdict, message = "INCOMPLETE", "Stopped"
        restored = "No settings changed"
        report = None
        try:
            device, com = devices()
            hid, _, serial = drivers()
            with ExitStack() as stack:
                handle = hid.device()
                handle.open_path(device["path"])
                stack.callback(handle.close)
                control = Control(handle)
                if mode != "recover":
                    port = stack.enter_context(serial.Serial(com,115200,timeout=.005))
                    port.reset_input_buffer()
                before = control.snapshot()
                self.check()
                if mode == "recover":
                    before = json.loads(BACKUP.read_text(encoding="utf8"))
                else:
                    if before != control.snapshot():
                        raise RuntimeError("Unstable settings. Close other controllers.")
                    stamp = datetime.now().strftime("%Y-%m-%d %H-%M-%S-%f")
                    report = FOLDER / (stamp + " - DSP benchmark.txt")
                    log = stack.enter_context(report.open("x",encoding="utf8",buffering=1))
                    print("Original HID settings", json.dumps(before), file=log)
                    with BACKUP.open("x", encoding="utf8") as fp:
                        json.dump(before, fp)
                changed = mode == "recover"
                def before_edit():
                    nonlocal changed
                    self.check()
                    changed = True
                try:
                    if mode == "recover":
                        verdict, message = "RESTORED", "Recovery complete"
                    else:
                        self.update(message="Checking playback", report=report.name, restored="Backup saved")
                        verdict, message = measure(control,port,mode=="short",self.check,self.update,log,before_edit)
                finally:
                    if changed:
                        self.update(message="Restoring and verifying original settings")
                        restored = "Recovery needed. Reconnect the same DAC and use Restore backup."
                        control.apply(before)
                        restored = "Original settings verified"
                    BACKUP.unlink()
        except Cancelled:
            verdict, message = "STOPPED", "Test stopped"
        except Exception as exc:
            verdict, message = "INCOMPLETE", str(exc) or type(exc).__name__
        finally:
            if report:
                try:
                    with report.open("a", encoding="utf8") as fp:
                        print("\nDSP BENCHMARK |", verdict, "|", message, "|", restored, file=fp)
                        print("Stage             CPU0%  CPU1% Mean us Peak us Delta us   Swaps   Clips  Result", file=fp)
                        for r in self.view()["results"]:
                            delta = f"{r['delta']:+.1f}" if 'delta' in r else "-"
                            print(f"{r['name']:16} {r['cpu0']:6.1f} {r['cpu1']:6.1f} {r['mean']:7.1f} "
                                  f"{r['peak']:7} {delta:8} {r['swaps']:7} {r['clips']:7}  "
                                  f"{r['verdict']} {r['notes']}",file=fp)
                except OSError as exc:
                    message += f" Report error: {exc}"
            self.update(message=message, verdict=verdict, restored=restored, active=False)
            print(verdict, message, restored, flush=True)

    def close(self):
        with self.lock:
            self.exiting.set()
            self.stop.set()
            worker = self.worker
        if worker:
            worker.join()


def make_server(session):
    token = secrets.token_hex(24)
    page = (HERE / "benchmark.html").read_text(encoding="utf-8-sig").replace("__TOKEN__", token).encode()

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def send(self, data, kind="application/json", status=200):
            self.send_response(status)
            self.send_header("Content-Type", kind + "; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Frame-Options", "DENY")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.end_headers()
            self.wfile.write(data)

        def do_GET(self):
            if self.headers.get("Host") != address:
                return self.send_error(403)
            if self.path == "/":
                self.send(page,"text/html")
            elif self.path == "/state" and self.headers.get("X-Session") == token:
                self.send(json.dumps(session.view()).encode())
            else:
                self.send_error(404)

        def do_POST(self):
            if (self.headers.get("Host") != address or self.headers.get("X-Session") != token
                    or self.headers.get("Origin") != "http://"+address):
                return self.send_error(403)
            if self.path == "/exit":
                session.close()
                try:
                    self.send(json.dumps(session.view()).encode())
                finally:
                    self.server.shutdown()
                return
            if self.path in ("/full","/short","/recover"):
                if not session.start(self.path[1:]):
                    return self.send(b"{}",status=409)
            elif self.path == "/stop":
                session.stop.set()
            elif self.path == "/reports":
                os.startfile(FOLDER)
            else:
                return self.send_error(404)
            self.send(b"{}")

    server = ThreadingHTTPServer(("127.0.0.1",0),Handler)
    address = f"127.0.0.1:{server.server_port}"
    return server, "http://"+address


def serve():
    import webbrowser
    FOLDER.mkdir(parents=True,exist_ok=True)
    session = Session()
    server, url = make_server(session)
    with server:
        print("DSP benchmark at", url, "| Use Exit in the page or Ctrl+C here to close.")
        try:
            webbrowser.open(url)
            server.serve_forever(poll_interval=.1)
        except KeyboardInterrupt:
            print("Stopping benchmark...")
        finally:
            session.close()


if __name__ == "__main__":
    serve()
