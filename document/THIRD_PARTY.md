# Third-party components and references

The original Pico HPDP DAC software uses [GPL-3.0-only](../LICENSE). The components below retain their upstream licenses and notices.

## Included or adapted material

| Component | Origin and notices |
| --- | --- |
| USB stack | [TinyUSB](https://github.com/hathach/tinyusb) is included under [firmware/third_party/tinyusb](../firmware/third_party/tinyusb). Keep the [MIT license](../firmware/third_party/tinyusb/LICENSE) and individual file notices. Some bundled files have their own terms. |
| SDK import and build dependency | [pico_sdk_import.cmake](../firmware/pico_sdk_import.cmake) carries the Raspberry Pi BSD 3-Clause notice. Building uses Pico SDK 2.3.1. See the [SDK license](https://github.com/raspberrypi/pico-sdk/blob/master/LICENSE.TXT) and notices in the SDK version used to build the release. |
| I²S output | [i2s_tone.pio](../firmware/src/i2s_tone.pio) credits Raspberry Pi and adapts [audio_i2s.pio](https://github.com/raspberrypi/pico-extras/blob/master/src/rp2_common/pico_audio_i2s/audio_i2s.pio) under the [Pico Extras BSD 3-Clause license](../firmware/third_party/pico-extras/LICENSE.TXT). |
| OLED bitmap font | [oled.c](../firmware/src/oled.c) uses the 95 printable ASCII glyphs from [Adafruit GFX glcdfont.c](https://github.com/adafruit/Adafruit-GFX-Library/blob/2f0b8dfb1ac8f1d8efefe6eca3d9b04dd8df4cf3/src/glcdfont.c), bytes 160 through 634 inclusive. The five column bytes per glyph are unchanged. Keep the [BSD-2-Clause notice](../firmware/third_party/adafruit-gfx/LICENSE.txt). |

Before a binary release, assemble the applicable license texts, copyright notices and disclaimers with the download. Check the actual SDK, linked libraries and bundled components used for that build.

## Design references

The filter math follows the [Audio EQ Cookbook](https://www.w3.org/TR/audio-eq-cookbook/). The following projects were reviewed as design references.

- [td2sk/pico-dac2](https://github.com/td2sk/pico-dac2/tree/52bb85dd36cad2e2f5db9f7409dcfa7687f579f2)
- [WeebLabs/DSPi](https://github.com/WeebLabs/DSPi/tree/fb9a254eb8af08753ff354504b300ebaf1b5282f)
- [sh1ura/USB-DAC-with-interactive-Parametric-EQ](https://github.com/sh1ura/USB-DAC-with-interactive-Parametric-EQ/tree/592f7f9304632c8b42ccde2ae39208c89a3b9042)

At commit `caf3427`, a comparison of source revisions in project history against these snapshots found shared SDK import code and 94 of 95 matching glyphs in DSPi. Its [display source](https://github.com/WeebLabs/DSPi/blob/fb9a254eb8af08753ff354504b300ebaf1b5282f/firmware/DSPi/control_surfaces_display.c) describes a classic public-domain font. The owner recalls generating the earlier table with Hydrogen 4 in AGY. Its provenance was uncertain, so V1 replaces it with the documented Adafruit subset above.

The check searched for contiguous matching sequences of 35 or more source tokens, ignoring whitespace and C-style comments and excluding the vendored USB tree. It found no other matches in the scanned files. Shorter fragments, renamed or rewritten code and other upstream revisions may escape this check.
