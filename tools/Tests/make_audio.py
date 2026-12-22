# SPDX-License-Identifier: GPL-3.0-only
"""Generate original, low-level PCM stereo files with no audio dependencies."""
from functools import lru_cache
from math import exp, pi, sin
from pathlib import Path
import wave

ROOT = Path(__file__).absolute().parents[1] / "Test Audio"
RATES = (44100, 48000, 88200, 96000)


def render(rate, width):
    # Generate each format directly at its native precision. One beat = 0.5 s.
    scale = (1 << (8 * width - 1)) - 1
    count = rate // 2

    @lru_cache(None)
    def voice(note):
        f = 2 * pi * 440 * 2 ** ((note - 69) / 12) / rate
        return [round(scale * 0.035 * min(1, i*200/rate, (count-1-i)*60/rate)
                      * exp(-5*i/rate) * (sin(f*i) + 0.18*sin(2*f*i)))
                for i in range(count)]

    @lru_cache(None)
    def beat(bass, melody, side=0):
        low, high = voice(bass), voice(melody)
        data = bytearray()
        for a, b in zip(low, high):
            l, r = a+b, a+b
            if side == -1:
                r = 0
            elif side == 1:
                l = 0
            else:
                l = a + b * 3 // 4
                r = a * 3 // 4 + b
            data.extend(l.to_bytes(width, "little", signed=True))
            data.extend(r.to_bytes(width, "little", signed=True))
        return bytes(data)

    left = beat(57, 69, -1) * 4
    right = beat(64, 76, 1) * 4
    melody = (69, 72, 76, 79, 76, 72, 71, 67, 65, 69, 72, 76, 74, 72, 69, 65,
              67, 72, 76, 79, 83, 79, 76, 72, 71, 74, 79, 81, 79, 74, 71, 67)
    music = b"".join(beat((45, 41, 48, 43)[i//8], n) for i, n in enumerate(melody))
    return left + right, music * 2


def write(path, rate, width, samples):
    with wave.open(str(path), "wb") as f:
        f.setparams((2, width, rate, 0, "NONE", "PCM"))
        f.writeframes(samples)


def generate():
    folder = ROOT / "Formats"
    folder.mkdir(exist_ok=True, parents=True)
    names = []
    for width in (2, 3):
        for rate in RATES:
            name = f"{len(names)+1:02d} - {width*8}bit - {rate}Hz.wav"
            print(name, flush=True)
            intro, music = render(rate, width)
            write(folder / name, rate, width, intro + music)
            names.append(name)
            if rate == 96000 and width == 3:
                write(ROOT / "Repeat - 24bit - 96000Hz.wav", rate, width, music)
    (folder / "All formats.m3u8").write_text("#EXTM3U\n" + "\n".join(names) + "\n", encoding="utf8")


if __name__ == "__main__":
    generate()
