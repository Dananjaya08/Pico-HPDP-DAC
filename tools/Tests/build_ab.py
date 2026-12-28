# SPDX-License-Identifier: GPL-3.0-only
"""Experimental A/B build. Does not open USB or flash a device."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import zlib

import build_firmware as fw

BUILD = fw.SOURCE / "build" / "ab"
OUT = fw.OUTPUT.parent / "AB"


def package(image, revision):
    if not 4096 <= len(image) <= 256*1024 or len(image)%4:
        raise ValueError("Unexpected application size")
    if not 1 <= len(revision) <= 12:
        raise ValueError("Invalid revision")
    head = struct.pack("<8sII12s", b"HPDPAB01", len(image), zlib.crc32(image), revision.encode("ascii"))
    return head + struct.pack("<I", zlib.crc32(head)) + image


def main():
    tools = fw.tools(Path.home()/".pico-sdk", Path(os.environ["LOCALAPPDATA"])/"HPDP/tools")
    env = dict(os.environ, PICO_SDK_PATH=str(tools["sdk"]), PICO_TOOLCHAIN_PATH=str(tools["arm"]))
    cmake = tools["cmake"]/"bin/cmake.exe"
    BUILD.mkdir(parents=True, exist_ok=True)
    log = BUILD/"build.log"
    # Ninja may leave stale post-link products if only the binary was removed.
    for elf in ("hpdp_loader.elf","pico_hpdp_dac.elf"):
        (BUILD/elf).unlink(missing_ok=True)
    with log.open("w", encoding="utf8") as f:
        for args in [
            ["--fresh","-S",fw.SOURCE,"-B",BUILD,"-G","Ninja","-DDAC_AB=ON",
             "-DCMAKE_BUILD_TYPE=Release",f"-DPython3_EXECUTABLE={sys.executable}",
             f"-DCMAKE_MAKE_PROGRAM={tools['ninja']/'ninja.exe'}",
             f"-Dpicotool_DIR={tools['picotool']}",f"-Dpioasm_DIR={tools['pioasm']}"],
            ["--build", BUILD, "--target", "hpdp_loader", "pico_dac_stage3a", "--parallel","8"]]:
            print("Building A/B firmware. Log",log,flush=True)
            subprocess.run([cmake,*args], cwd=fw.ROOT, env=env, stdout=f,
                           stderr=subprocess.STDOUT, check=True)
    loader = (BUILD/"hpdp_loader.uf2").read_bytes()
    fw.validate_uf2(loader)
    if len(loader)>2*0xff000:
        raise ValueError("Loader overlaps slot metadata")
    revision = subprocess.check_output(["git","rev-parse","--short=7","HEAD"],cwd=fw.ROOT,text=True).strip()
    image = (BUILD/"pico_hpdp_dac.bin").read_bytes()
    if b"Git "+revision.encode() not in image:
        raise ValueError("App revision mismatch")
    if b"Git "+revision.encode()+b"-dirty" in image:
        revision += "-dev"
    data = package(image,revision)
    OUT.mkdir(parents=True, exist_ok=True)
    for name, blob in [(f"Application-{revision}.bin",data),(f"Install-loader-{revision}.uf2",loader)]:
        path = OUT/name
        path.with_suffix(".tmp").write_bytes(blob)
        path.with_suffix(".tmp").replace(path)
        print(path, len(blob), "bytes")
    print("Experimental. Start with the updater instructions in document/AB-UPDATES.md.")


if __name__ == "__main__":
    main()
