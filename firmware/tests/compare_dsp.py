# SPDX-License-Identifier: GPL-3.0-only
"""Compile the same DMA trace driver against a Git baseline and the working tree."""
import argparse
from pathlib import Path
import subprocess
import tempfile

FIRMWARE = Path(__file__).resolve().parents[1]
DRIVER = FIRMWARE / "tests/dsp_trace.c"
MODULES = ("peq.c", "limiter.c", "direct.c", "i2s_audio.c")


def trace(source, folder, cc):
    exe = folder / "trace.exe"
    data = folder / "trace.bin"
    subprocess.run([*cc, "-std=c11", "-O2", "-I", source, DRIVER,
                    *(source / name for name in MODULES), "-lm", "-o", exe], check=True)
    subprocess.run([exe, data], check=True)
    result = data.read_bytes()
    if len(result) != 16000 * (96 + 7) * 4:
        raise SystemExit(f"Unexpected trace length {len(result)}")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", default="8255caf")
    parser.add_argument("--cc", nargs="+", default=["cc"], help="C compiler, e.g. zig cc")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        src = folder / "reference"
        src.mkdir()
        def git(*cmd):
            return subprocess.check_output(["git", *cmd], cwd=FIRMWARE.parent)
        rev = git("rev-parse", "--verify", "--end-of-options", args.base + "^{commit}").decode().strip()
        for name in git("ls-tree", "--name-only", rev + ":firmware/src").decode().splitlines():
            if name.endswith(".h") or name in MODULES:
                (src / name).write_bytes(git("show", rev + ":firmware/src/" + name))
        reference = trace(src, folder, args.cc)
        current = trace(FIRMWARE / "src", folder, args.cc)
        if reference != current:
            byte = next(i for i, pair in enumerate(zip(reference, current)) if pair[0] != pair[1])
            block, word = divmod(byte // 4, 103)
            field = f"DMA word {word}" if word < 96 else f"diagnostic {word - 96}"
            raise SystemExit(f"Mismatch at block {block}, {field} (zero-based)")
        print(f"PASS against {rev[:7]} | 768000 stereo frames and 16000 diagnostic snapshots")


if __name__ == "__main__":
    main()
