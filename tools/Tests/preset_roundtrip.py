# SPDX-License-Identifier: GPL-3.0-only
"""Opt-in hardware test. Requires a saved preset, one free ID and a matching package."""
import argparse
from datetime import datetime
import json
from pathlib import Path
import secrets
import struct
import time
from ab_install import (APP, LOADER, HERE, Link, connect, enter_loader, install_lock,
                        package, running, snapshot, verify, wait_loader)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def settled(link):
    deadline = time.monotonic() + 6
    while time.monotonic() < deadline:
        flags = link.query(5, app=True)[18]
        require(not flags & 2, "Preset storage error")
        if not flags & 1:
            return
        time.sleep(.1)
    raise TimeoutError("Preset write still pending")


def action(link, op, index, name=b""):
    link.query(op, bytes([index]) + name, app=True)
    settled(link)
    return snapshot(link)


def load(link, index):
    result = action(link, 0x11, index)
    require(result[0] == index, "Unexpected active preset")
    return result


def change_name(names, index, name):
    return names[:index] + (name.ljust(16, b"\0"),) + names[index+1:]


def save_probe(link, base, index, token, trim, previous):
    # Only the empty slot or the exact probe from the previous boot may be written.
    require(snapshot(link) == previous, "Preset changed before probe")
    old = previous[1][index].rstrip(b"\0")
    require(old in (b"", token), "Refusing to overwrite an occupied slot")
    gain = struct.pack("<h", trim)
    link.query(6, gain, app=True)
    require(link.query(0x10, bytes([index]), app=True)[8:24] == previous[1][index],
            "Probe name changed")
    saved = action(link, 0x12, index, token)
    expected = (index, change_name(base[1], index, token),
                base[2][:1] + gain + base[2][3:], base[3])
    require(saved == expected, "Test save differs from intended settings")
    return saved


def restore(link, base, index, token, probes):
    settled(link)
    names = tuple(link.query(0x10, bytes([i]), app=True)[8:24] for i in range(len(base[1])))
    owned = change_name(base[1], index, token)
    require(names in (base[1], owned), "Library changed. Manual review required.")
    if names == owned:
        probe = load(link, index)
        require(probe in probes, "Unexpected test contents. Refusing deletion.")
        require(load(link, base[0]) == (base[0], owned, *base[2:]), "Original preset changed")
        require(snapshot(link)[1] == owned, "Unexpected library before cleanup")
        action(link, 0x14, index)
    else:
        load(link, base[0])
    require(snapshot(link) == base, "Original settings or names differ after cleanup")


def encode(state):
    return dict(active=state[0], names=[n.hex() for n in state[1]], dsp=state[2].hex(),
                bands=[b.hex() for b in state[3]])


def run(raw, index, reference, log):
    build, crc = package(raw)
    require(b"HPDP-UNCONFIRMED-TRIAL" not in raw, "Test image refused")
    token = ("Probe-" + secrets.token_hex(4)).encode()
    with connect(APP) as dev:
        link = Link(dev)
        start, current = running(link)
        require(current == crc, "Package must match the running image")
        info = link.query(1, app=True)
        require(not info[24] and not info[26], "Disable Direct and channel swap first")
        base = snapshot(link)
        require(8 <= index < len(base[1]) and not any(base[1][index]), "Need empty user slot")
        require(8 <= reference < len(base[1]) and any(base[1][reference]), "Missing reference")
    log("Original", build, f"{crc:08X}", "slot", "AB"[start], json.dumps(encode(base)))
    log("Probe", index, token.decode(), "reference", reference)
    if input("Mute amp, stop audio and exclusive access, close clients. Type TEST: ") != "TEST":
        return
    probes = []
    changed = False
    try:
        with connect(APP) as dev:
            link = Link(dev)
            require(running(link) == (start,crc) and snapshot(link) == base, "Device changed")
            changed = True
            original = load(link, reference)
            log("Reference", json.dumps(encode(original)))
            require(load(link, base[0]) == base, "Failed to recall original")
        previous = base
        for slot, trim in ((start, -171), (1-start, -183)):
            with connect(APP) as dev:
                link = Link(dev)
                require(running(link) == (slot,crc), "Unexpected slot")
                probe = save_probe(link, base, index, token, trim, previous)
                probes.append(probe)
                log("Saved in", "AB"[slot], json.dumps(encode(probe)))
                require(enter_loader(link, (slot,crc)) == probe, "Unexpected pre-update state")
            wait_loader()
            with connect(LOADER) as dev:
                Link(dev).install(raw, slot)
            verify(1-slot,crc)
            with connect(APP) as dev:
                link = Link(dev)
                require(snapshot(link) == probe, "Boot did not recall probe")
                expected = (reference, probe[1], *original[2:])
                require(load(link, reference) == expected, "Reference changed across update")
                previous = load(link, index)
                require(previous == probe, "Probe recall mismatch")
                log("Verified probe and reference on", "AB"[1-slot])
    finally:
        if changed:
            with connect(APP) as dev:
                link = Link(dev)
                require(running(link)[1] == crc, "Unexpected firmware. Check saved report.")
                restore(link,base,index,token,probes)
                log("Original settings and library verified", "AB"[running(link)[0]])
    log("PASS preset round trip")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("--empty", required=True, type=int)
    parser.add_argument("--reference", required=True, type=int)
    args = parser.parse_args()
    folder = HERE.parent / "Reports" / "Presets"
    folder.mkdir(parents=True,exist_ok=True)
    path = folder / datetime.now().strftime("%Y-%m-%d %H-%M-%S - Preset round trip.txt")
    print(path)
    with install_lock(), path.open("x",encoding="utf8") as fp:
        def log(*parts):
            print(*parts,flush=True)
            print(*parts,file=fp,flush=True)
        run(args.package.read_bytes(),args.empty,args.reference,log)
