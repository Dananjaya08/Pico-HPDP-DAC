# SPDX-License-Identifier: GPL-3.0-only
"""Install an A/B package via the HPDP application or bootloader."""
import argparse
from contextlib import contextmanager
from pathlib import Path
import re
import secrets
import tempfile
import struct
import sys
import time
from zlib import crc32

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / ".deps"))
APP, LOADER = 0xdacc, 0xdacd
MAGIC = b"HPDPAB01"


def package(raw):
    if not 4128 <= len(raw) <= 262176 or len(raw) % 4:
        raise ValueError("Invalid package size")
    magic, length, crc, build, header_crc = struct.unpack("<8sII12sI", raw[:32])
    build = build.rstrip(b"\0")
    if (magic != MAGIC or length != len(raw)-32 or crc32(raw[32:]) != crc
            or crc32(raw[:28]) != header_crc or not re.fullmatch(rb"[a-f0-9]{7,12}(-dev)?", build)):
        raise ValueError("Wrong package or checksum")
    return build.decode(), crc


def detect(pid=None):
    import hid
    devices = [d for d in hid.enumerate(0xcafe, 0)
               if d["product_id"] in (APP, LOADER) and d["usage_page"] == 0xff00]
    if len(devices) != 1 or (pid is not None and devices[0]["product_id"] != pid):
        raise OSError("Connect one DAC in the requested mode")
    return devices[0]


@contextmanager
def connect(pid):
    import hid
    device = detect(pid)
    dev = hid.device()
    dev.open_path(device["path"])
    try:
        yield dev
    finally:
        dev.close()


class Link:
    def __init__(self, dev):
        self.dev = dev
        self.seq = secrets.randbelow(256)
        self.ignored = self.retries = 0

    def query(self, cmd, data=b"", offset=0, app=False):
        # GET_LIMITER clears a meter. Never replay it, reboot or any flash command.
        retryable = cmd in ((1, 2, 5, 0x10) if app else (1,))
        for attempt in range(2 if retryable else 1):
            self.retries += attempt
            self.seq = (self.seq+1) % 256
            packet = bytes([1 if app else 0xab, cmd, self.seq])
            if not app:
                packet += struct.pack("<BI", len(data), offset)
            report = b"\0" + (packet + data).ljust(64, b"\0")
            if len(report) != 65 or self.dev.write(report) != 65:
                raise OSError("Incomplete HID write")
            expected = bytes([packet[0], cmd | (128 if app else 0), self.seq])
            deadline = time.monotonic() + (30 if not app and cmd == 4 else 1)
            while (remaining := deadline - time.monotonic()) > 0:
                reply = bytes(self.dev.read(64, max(1, int(remaining*1000))))
                if not reply:
                    break
                if reply[:3] != expected:
                    self.ignored += 1
                    continue
                if len(reply) != 64 or reply[3]:
                    raise OSError(f"Malformed or rejected HID command {cmd:#04x}")
                if app and cmd == 2 and reply[4:5] != data[:1]:
                    self.ignored += 1
                    continue
                return reply
        raise OSError(f"No matching HID acknowledgement for {cmd:#04x}")

    def identify(self):
        info = self.query(1)
        if info[8:16] != MAGIC or info[16] > 2:
            raise ValueError("Unexpected loader")
        return info[16]

    def install(self, raw, good):
        package(raw)
        if self.identify() != good:
            raise ValueError("Loader state changed")
        self.query(2, raw[:32])
        image = raw[32:]
        for pos in range(0, len(image), 56):
            data = image[pos:pos+56]
            ack = self.query(3, data, pos)
            if int.from_bytes(ack[4:8], "little") != pos+len(data):
                raise OSError("Transfer offset mismatch")
            if pos % (56*128) == 0:
                print(f"Uploading {100*pos//len(image)}%")
        print("Writing flash. Keep USB connected through both restarts.")
        self.query(4, offset=len(image))


def running(link):
    info = link.query(1, app=True)
    if info[28] != 1 or info[29] > 1:
        raise ValueError("This application does not report a confirmed A/B slot")
    return info[29], int.from_bytes(info[30:34], "little")


def snapshot(link):
    status = link.query(5, app=True)
    if status[18] & 7:
        raise ValueError("Save pending, storage error or unsaved edits. Resolve before updating")
    info = link.query(1, app=True)
    names = tuple(link.query(0x10, bytes([i]), app=True)[8:24] for i in range(info[22]))
    bands = tuple(link.query(2, bytes([i]), app=True)[9:19] for i in range(10))
    end = link.query(5, app=True)
    if status[17:20] != end[17:20]:
        raise ValueError("Settings changed during read")
    # Exclude sample rate, volatile Direct and channel swap.
    return status[17], names, info[4:5] + info[10:22], bands


def enter_loader(link, expected):
    if running(link) != expected:
        raise ValueError("Running firmware changed")
    before = snapshot(link)
    if link.query(0x20, b"\x02DACUPDATE", app=True)[4] != 2:
        raise OSError("Loader entry not acknowledged")
    return before


def wait_loader():
    for _ in range(60):
        time.sleep(.25)
        try:
            detect(LOADER)
            return
        except OSError:
            pass
    raise OSError("Loader did not reconnect. No package sent")


def verify(slot, crc):
    deadline = time.monotonic() + 30
    while time.monotonic() < deadline:
        time.sleep(1)
        try:
            with connect(APP) as dev:
                info = Link(dev).query(1, app=True)
        except OSError:
            continue
        if info[28:34] != struct.pack("<BBI", 1, slot, crc):
            raise ValueError("Different build or slot running. Possible rollback.")
        return
    raise OSError("Trial unconfirmed. Check the running build before retrying.")


@contextmanager
def install_lock():
    # Keep the lock across both USB identities. Process exit releases it.
    with (Path(tempfile.gettempdir()) / "hpdp-ab-install.lock").open("a+b") as lock:
        lock.seek(0)
        try:
            if sys.platform == "win32":
                import msvcrt
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as exc:
            raise OSError("Could not lock updater. Close other native installers.") from exc
        yield


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install", nargs="?", const="", metavar="PACKAGE")
    args = parser.parse_args()
    with install_lock():
        run(args)


def run(args):
    pid = detect()["product_id"]
    with connect(pid) as dev:
        link = Link(dev)
        if pid == APP:
            good, current = running(link)
            info = link.query(1, app=True)
            if info[34] == 1:
                print("Logs:", ("Off", "USB", "UART", "USB + UART")[info[35] & 3])
            print(f"Running slot {'AB'[good]}, CRC {current:08X}")
        else:
            good = link.identify()
            print("HPDPAB01 connected.", ("Confirmed A", "Confirmed B", "No confirmed app")[good])
    if args.install is None:
        return
    if args.install:
        path = Path(args.install)
    else:
        files = sorted((HERE.parent / "Firmware" / "AB").glob("Application-*.bin"),
                       key=lambda f: f.stat().st_mtime, reverse=True)
        if not files:
            raise ValueError("No Application .bin found in tools/Firmware/AB")
        for i, path in enumerate(files, 1):
            print(i, path.name)
        index = int(input("Select package number [1]: ") or "1")
        if not 1 <= index <= len(files):
            raise ValueError("Invalid selection")
        path = files[index-1]
    raw = path.read_bytes()
    build, crc = package(raw)
    if b"HPDP-UNCONFIRMED-TRIAL" in raw:
        raise ValueError("Refusing watchdog test image in normal installer")
    slot = int(good == 0)
    print(f"Build {build}, CRC {crc:08X}, target slot {'AB'[slot]}")
    print("Trust only local builds. Save edits, stop audio, disable exclusive access, mute or disconnect amp.")
    print("Release BACK and close other controllers. Keep only this DAC connected.")
    if input("Type INSTALL to proceed, Enter to cancel: ").strip() != "INSTALL":
        return
    before = None
    if pid == APP:
        with connect(APP) as dev:
            before = enter_loader(Link(dev), (good, current))
        print("Waiting for HID loader...")
        wait_loader()
    with connect(LOADER) as dev:
        Link(dev).install(raw, good)
    verify(slot, crc)
    print(f"Verified {build} in slot {'AB'[slot]}. Check volume before unmuting.")
    if before is not None:
        with connect(APP) as dev:
            after = snapshot(Link(dev))
        if before != after:
            raise ValueError("Firmware verified but preset comparison failed. Check settings")
        print(f"Matched {len(after[1])} preset names, active ID {after[0]}, DSP and ten bands.")


if __name__ == "__main__":
    try:
        main()
    except ImportError:
        sys.exit("Install hidapi with python -m pip install hidapi")
    except (ValueError, OSError, EOFError) as error:
        sys.exit(f"{error}. For loader mode hold BACK, tap RESET, then release BACK.")
