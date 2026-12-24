# SPDX-License-Identifier: GPL-3.0-only
"""Build a local RP2350 UF2 from the Windows toolbox, without flashing."""
import hashlib
import http.client
import os
from pathlib import Path
import struct
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "firmware"
BUILD = SOURCE / "build" / "toolbox"
OUTPUT = ROOT / "tools" / "Firmware" / "Pico HPDP DAC.uf2"
GITHUB = "https://github.com/"
PI_TOOLS = GITHUB + "raspberrypi/pico-sdk-tools/releases/download/v2.3.1-0/"
# Pin upstream archives, including their SHA-256, instead of following latest.
# Installed path under ~/.pico-sdk, identifying file, URL, digest.
PACKAGES = {
    "sdk": ("sdk/2.3.1", "pico_sdk_init.cmake",
            GITHUB + "raspberrypi/pico-sdk/releases/download/2.3.1/pico-sdk-2.3.1.tar.gz",
            "4cd9f1f36feb34b6853ca866b5e0d977e3d344a361b9b7c94ae383693303591a"),
    "pioasm": ("tools/2.3.1/pioasm", "pioasmConfig.cmake",
               PI_TOOLS + "pico-sdk-tools-2.3.1-x64-win.zip",
               "c5d18dae371eb088da61a038ccf56a23fbd19171a319461efebeae1646c06ade"),
    "picotool": ("picotool/2.3.1/picotool", "picotoolConfig.cmake",
                 PI_TOOLS + "picotool-2.3.1-x64-win.zip",
                 "68730be0813f8f35be2cca147cf7f1572662d5dcf0f5ba468e02a6dd9e85db2b"),
    "ninja": ("ninja/v1.13.2", "ninja.exe",
              GITHUB + "ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip",
              "07fc8261b42b20e71d1720b39068c2e14ffcee6396b76fb7a795fb460b78dc65"),
    "cmake": ("cmake/v4.3.4", "bin/cmake.exe",
              GITHUB + "Kitware/CMake/releases/download/v4.3.4/cmake-4.3.4-windows-x86_64.zip",
              "86e5fcafb38bdf58346a78b187c7b6b4f252ae5242cffe24c463a92bbd2e77d1"),
    "arm": ("toolchain/15_2_Rel1", "bin/arm-none-eabi-gcc.exe",
            GITHUB + "xpack-dev-tools/arm-none-eabi-gcc-xpack/releases/download/"
            "v15.2.1-1.1/xpack-arm-none-eabi-gcc-15.2.1-1.1-win32-x64.zip",
            "bae6a3d1667697ce750c3b13d6d26d80973ecedc2cc87bf04869e83447fd93ea"),
}


def install(name, cache):
    _, marker, url, expected = PACKAGES[name]
    dest = cache / (name + "-" + expected[:12])
    if not dest.exists():
        if url.endswith(".tar.gz") and not hasattr(tarfile, "data_filter"):
            raise ValueError("Use Python 3.12 or newer for SDK extraction.")
        cache.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=cache) as tmp:
            archive = Path(tmp) / "package"
            print("Downloading", url.rsplit("/", 1)[1], flush=True)
            digest = hashlib.sha256()
            with urllib.request.urlopen(url, timeout=60) as response, archive.open("wb") as out:
                total = response.headers.get("Content-Length", "")
                total = int(total) if total.isdigit() else 0
                while True:
                    chunk = response.read(1024 * 1024)
                    if not chunk:
                        break
                    digest.update(chunk)
                    out.write(chunk)
                    progress = f" / {total / 1e6:.1f} MB ({out.tell() * 100 // total}%)" if total else " MB"
                    print(f"\r  {out.tell() / 1e6:.1f}{progress}", end="", flush=True)
            if digest.hexdigest() != expected:
                raise ValueError(f"{name} checksum mismatch. Download discarded.")
            print("  Verified. Extracting...", flush=True)
            files = Path(tmp) / "files"
            if url.endswith(".zip"):
                with zipfile.ZipFile(archive) as package:
                    package.extractall(files)
            else:
                with tarfile.open(archive, "r:gz") as package:
                    package.extractall(files, filter="data")
            files.rename(dest)
    found = next(dest.rglob(marker), None)
    if not found:
        raise ValueError(f"Missing {marker} in {dest}")
    return found.parents[len(Path(marker).parts) - 1]


def tools(home, cache):
    paths = {}
    for name, (folder, marker, _, _) in PACKAGES.items():
        base = home / folder
        if not (base / marker).is_file():
            base = install(name, cache)
        paths[name] = base
        print(f"  {name}: {base}", flush=True)
    return paths


def validate_uf2(data):
    # RP2350 ARM secure image, optionally preceded by picotool's E10 block.
    if not data or len(data) % 512:
        raise ValueError("Incomplete UF2 file")
    start = 0
    blocks = len(data) // 512
    for i in range(blocks):
        offset = i * 512
        m1, m2, flags, addr, size, number, total, family = struct.unpack_from("<8I", data, offset)
        end = struct.unpack_from("<I", data, offset + 508)[0]
        if (m1, m2, end) != (0x0A324655, 0x9E5D5157, 0x0AB16F30) or size != 256:
            raise ValueError(f"Invalid UF2 block {i}")
        if (i == 0 and family == 0xE48BFF57 and addr == 0x10FEFF00
                and flags == 0xA000 and number == 0 and total == 2 and blocks > 1):
            start = 1
            continue
        if (family != 0xE48BFF59 or not flags & 0x2000 or number != i - start
                or total != blocks - start or addr != 0x10000000 + number * 256
                or addr >= 0x10FEF000):
            raise ValueError(f"Unexpected RP2350 firmware layout at block {i}")


def build(paths, log):
    env = os.environ.copy()
    env["PICO_SDK_PATH"] = str(paths["sdk"])
    env["PICO_TOOLCHAIN_PATH"] = str(paths["arm"])
    cmake = paths["cmake"] / "bin/cmake.exe"
    configure = [cmake, "--fresh", "-S", SOURCE, "-B", BUILD, "-G", "Ninja",
                 "-DCMAKE_BUILD_TYPE=Release", f"-DPython3_EXECUTABLE={sys.executable}",
                 f"-DCMAKE_MAKE_PROGRAM={paths['ninja'] / 'ninja.exe'}",
                 f"-Dpicotool_DIR={paths['picotool']}", f"-Dpioasm_DIR={paths['pioasm']}"]
    # Skip the default copy target. Publish only after the build passes checks.
    compile_fw = [cmake, "--build", BUILD, "--target", "pico_dac_stage3a",
                  "--parallel", str(min(os.cpu_count() or 2, 8))]
    image = BUILD / "pico_hpdp_dac.uf2"
    # The UF2 is a post-link byproduct. Force a new link even if Ninja
    # considers the ELF current and a prior UF2 was moved or replaced.
    (BUILD / "pico_hpdp_dac.elf").unlink(missing_ok=True)
    for label, command in [("Configuring", configure), ("Compiling", compile_fw)]:
        print(f"{label} Pico HPDP DAC...", flush=True)
        print(subprocess.list2cmdline(command), file=log, flush=True)
        subprocess.run(command, cwd=ROOT, env=env, stdout=log,
                       stderr=subprocess.STDOUT, check=True)
    data = image.read_bytes()
    validate_uf2(data)
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=OUTPUT.parent) as temp:
        ready = Path(temp) / OUTPUT.name
        ready.write_bytes(data)
        ready.replace(OUTPUT)
    print(f"\nBUILD OK | RP2350-Plus 16 MB | {len(data):,} bytes")
    print("SHA-256:", hashlib.sha256(data).hexdigest())
    print(OUTPUT)
    print("For local testing only. Hold BOOT while connecting USB, then copy the UF2")
    print("to the bootloader drive. Keep amplifier volume low during startup.")


def main():
    logfile = BUILD / "build.log"
    try:
        if not (SOURCE / "third_party/tinyusb/src/tusb.c").is_file():
            raise ValueError("Extract the entire project first. TinyUSB source is missing.")
        BUILD.mkdir(parents=True, exist_ok=True)
        print("Local development build | No automatic flashing")
        print("Checking tools. Missing packages download once (up to 395 MB).")
        with logfile.open("w", encoding="utf-8") as log:
            paths = tools(Path.home() / ".pico-sdk", Path(os.environ["LOCALAPPDATA"]) / "HPDP/tools")
            build(paths, log)
        return 0
    except subprocess.CalledProcessError:
        print("\nBUILD FAILED. Last compiler messages:")
        print("\n".join(logfile.read_text(encoding="utf-8", errors="replace").splitlines()[-14:]))
        print("Full log:", logfile)
    except (OSError, ValueError, http.client.HTTPException, tarfile.TarError, zipfile.BadZipFile) as exc:
        print("\nBUILD FAILED:", exc)
    print("No new firmware published. Correct the problem and run option 9 again.")
    return 1


if __name__ == "__main__":
    sys.exit(main())
