# SPDX-License-Identifier: GPL-3.0-only
"""Install an A/B package from an already running HPDP bootloader."""
from contextlib import contextmanager
from pathlib import Path
import re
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


@contextmanager
def connect(pid):
    import hid
    devices = [d for d in hid.enumerate(0xcafe, 0)
               if d["product_id"] in (APP, LOADER) and d["usage_page"] == 0xff00]
    if len(devices) != 1 or devices[0]["product_id"] != pid:
        raise OSError("Connect one DAC in the requested mode")
    dev = hid.device()
    dev.open_path(devices[0]["path"])
    try:
        yield dev
    finally:
        dev.close()


class Link:
    def __init__(self, dev):
        self.dev = dev
        self.seq = 0

    def query(self, cmd, data=b"", offset=0, app=False):
        self.seq = (self.seq+1) % 256
        packet = bytes([1 if app else 0xab, cmd, self.seq])
        if not app:
            packet += struct.pack("<BI", len(data), offset)
        report = b"\0" + (packet + data).ljust(64, b"\0")
        if len(report) != 65 or self.dev.write(report) != 65:
            raise OSError("Incomplete HID write")
        reply = bytes(self.dev.read(64, 30000 if cmd == 4 else 1000))
        expected = bytes([packet[0], cmd | (128 if app else 0), self.seq, 0])
        if len(reply) != 64 or reply[:4] != expected:
            raise OSError("Missing or invalid HID acknowledgement")
        return reply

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


def main():
    with connect(LOADER) as dev:
        link = Link(dev)
        good = link.identify()
        print("HPDPAB01 connected.", ("Confirmed A", "Confirmed B", "No confirmed app")[good])
        if sys.argv[1:] != ["--install"]:
            return
        files = sorted((HERE.parent / "Firmware" / "AB").glob("Application-*.bin"))
        if not files:
            raise ValueError("No Application .bin found in tools/Firmware/AB")
        for i, path in enumerate(files, 1):
            print(i, path.name)
        index = int(input("Select package number [1]: ") or "1")
        if not 1 <= index <= len(files):
            raise ValueError("Invalid selection")
        raw = files[index-1].read_bytes()
        build, crc = package(raw)
        slot = int(good == 0)
        print(f"Build {build}, CRC {crc:08x}, target slot {'AB'[slot]}")
        print("Trust only local builds. Stop audio, disable exclusive access, mute or disconnect amp.")
        print("Release BACK and close other controllers. Keep USB connected.")
        if input("Type INSTALL to proceed, Enter to cancel: ").strip() != "INSTALL":
            return
        link.install(raw, good)
    verify(slot, crc)
    print(f"Verified {build} in slot {'AB'[slot]}. Check volume before unmuting.")


if __name__ == "__main__":
    try:
        main()
    except ImportError:
        sys.exit("Install hidapi with python -m pip install hidapi")
    except (ValueError, OSError, EOFError) as error:
        sys.exit(f"{error}. For loader mode hold BACK, tap RESET, then release BACK.")
