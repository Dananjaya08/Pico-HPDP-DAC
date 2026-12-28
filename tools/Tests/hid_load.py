# SPDX-License-Identifier: GPL-3.0-only
"""Sample load through HID even when both diagnostic outputs are off."""
from datetime import datetime
from statistics import mean
import struct
import sys
import time

from ab_install import APP, HERE, Link, connect


def read(link):
    info = link.query(1, app=True)
    status = link.query(5, app=True)
    if info[34] != 1 or info[35] > 3 or status[21] != 1:
        raise ValueError("Requires logging controls and timing telemetry")
    rate = int.from_bytes(status[8:12], "little")
    if status[14] not in (16,24) or not rate:
        raise ValueError("Start playback first")
    if status[18] & 3 or status[20] not in (0,3):
        raise ValueError("Wait for saves and route changes")
    peak, total, count, clips, swaps = struct.unpack_from("<IIIII", status, 22)
    if not count:
        raise ValueError("Missing DMA timing window")
    route = ("off", "USB", "UART", "both")[info[35]]
    crc = int.from_bytes(info[30:34], "little")
    label = (f"{status[14]} bit / {rate} Hz | logs {route} | preset {status[17]} | "
             f"direct {status[20] & 1} | swap {status[42]} | image CRC {crc:08X}")
    return (label, swaps, status[19]), (status[4], status[5], peak, total/count, clips)


def sample(link, count=30):
    # Allow any prior settings write and its load window to clear.
    time.sleep(2.1)
    key, first = read(link)
    print(key[0])
    rows = []
    for i in range(count):
        time.sleep(1.02)
        current, row = read(link)
        if current != key:
            raise ValueError("Configuration or stream changed. Repeat with settings fixed.")
        rows.append(row)
        print(f"{i+1}/{count}  Core 0 {row[0]}%  Core 1 {row[1]}%  IRQ peak {row[2]} us")
    a,b,peak,avg,clips = zip(*rows)
    return (key[0] + f"\n{count} HID samples, rounded load readings. "
            "No USB continuity verdict.\n"
            f"Core 0 avg/peak {mean(a):.2f}% / {max(a)}%\n"
            f"Core 1 avg/peak {mean(b):.2f}% / {max(b)}%\n"
            f"IRQ mean {mean(avg):.1f} us, peak {max(peak)} us\n"
            f"Clamped samples {(clips[-1]-first[-1]) & 0xffffffff}\n")


if __name__ == "__main__":
    try:
        print("Keep playback and DSP fixed. Close the controller. No settings will change.")
        with connect(APP) as device:
            link = Link(device)
            result = sample(link)
            result += f"Unrelated replies {link.ignored}, read retries {link.retries}\n"
        folder = HERE.parent / "Reports" / "HID"
        folder.mkdir(exist_ok=True, parents=True)
        report = folder / datetime.now().strftime("%Y-%m-%d %H-%M-%S - HID load.txt")
        report.write_text(result, encoding="utf8")
        print(result, report)
    except (OSError, ValueError, ImportError) as error:
        sys.exit(str(error))
