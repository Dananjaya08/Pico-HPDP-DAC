# SPDX-License-Identifier: GPL-3.0-only
"""Controlled watchdog test on one A/B board with a confirmed application."""
import sys
import time
from ab_install import (APP, LOADER, HERE, Link, connect, enter_loader,
                        install_lock, package, running, snapshot, verify, wait_loader)

MARKER = b"HPDP-UNCONFIRMED-TRIAL"
IMAGE = HERE.parents[1] / "firmware/build/ab-rollback-test/DO-NOT-RELEASE.rollback"


def observe_trial(start):
    while time.monotonic() - start < 7:
        try:
            with connect(APP) as dev:
                if bytes(dev.read(64, 450)) == MARKER.ljust(64, bytes(1)):
                    print(f"Unconfirmed trial observed at {time.monotonic()-start:.2f}s")
                    return True
        except OSError:
            pass
        time.sleep(.1)
    return False


def test_board():
    raw = IMAGE.read_bytes()
    _, crc = package(raw)
    if MARKER not in raw:
        raise ValueError("Missing test marker")
    with connect(APP) as dev:
        good, original = running(Link(dev))
    if original == crc:
        raise ValueError("Unexpected test image already running")
    print(f"Keep {'AB'[good]} {original:08X}. Overwrite {'BA'[good]} with trial {crc:08X}.")
    print("Stop audio and exclusive mode, close other clients, mute amp, leave USB attached.")
    if input("Type ROLLBACK to proceed: ") != "ROLLBACK":
        return
    with connect(APP) as dev:
        before = enter_loader(Link(dev), (good, original))
    wait_loader()
    with connect(LOADER) as dev:
        Link(dev).install(raw, good)
    start = time.monotonic()
    observed = observe_trial(start)
    verify(good, original)
    elapsed = time.monotonic()-start
    print(f"Original slot and CRC verified at {elapsed:.2f}s")
    with connect(APP) as dev:
        after = snapshot(Link(dev))
    if before != after:
        raise ValueError("Preset comparison failed")
    print(f"Matched {len(after[1])} names, active preset {after[0]}, DSP and ten bands.")
    if not observed or elapsed < 7:
        raise ValueError("Original firmware recovered but trial evidence incomplete")
    print("PASS controlled rollback. Next normal update replaces the spent trial.")


if __name__ == "__main__":
    try:
        with install_lock():
            test_board()
    except (OSError, ValueError, EOFError, ImportError) as exc:
        sys.exit(f"REVIEW {exc}. Check running slot before further action.")
