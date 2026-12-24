# Pico HPDP DAC v1.0 release draft

Target board: Waveshare RP2350-Plus 16 MB with PCM5102A line output, a 128x64 OLED and four buttons. Use a suitable external amplifier for headphones.

## Build from source

V1 is planned as a source-only release. Download and extract the source archive, then follow the [Windows x64 build instructions](../README.md#windows-x64-toolbox-build). Option **9** builds the UF2 locally. The same firmware supports Windows and Android playback. Flashing is manual.

## Features

- USB Audio Class 2 stereo at 16 or 24 bits and 44.1, 48, 88.2 or 96 kHz.
- Ten-band parametric EQ, preamp, bass boost, stereo width, crossfeed, channel balance and limiter.
- Eight factory presets and ten user slots. Save during playback and recall from the OLED.
- Direct Mode bypasses DSP. USB media keys, WebHID control and USB or UART logs share one firmware image.

## Evidence and limitations

The [test record](PROJECT_CONTEXT.md#rapid-peq-changes-at-96-khz) includes Windows 24/96 stress and reset checks. A previous Android build passed a 30-minute 24/96 run. The latest Android 24/96 playback retest passed for 30 seconds. Locking the phone only in the final second left sustained screen-off playback unverified. Earlier Android format transitions recorded three underruns. The Windows 30-minute run remains incomplete. PCM comparisons cover firmware buffers only.

## Maintainer review

- **USB IDs.** The [development pair](../firmware/src/usb_ids.h) is temporary. Follow the [distribution checklist](../README.md#usb-identifiers-and-distribution). A possible application route is [pid.codes](https://pid.codes/howto/). Explain why this firmware for a standard board needs a shared ID for controller discovery and serial diagnostics. No allocation has been requested.
- **Font and notices.** Check [component provenance](THIRD_PARTY.md). Retain a documented font source and applicable notices. Alternatives include the [U8g2 X11 bitmap families](https://github.com/olikraus/u8g2/wiki/fntlistallplain). Check the chosen font's own license and render the longest preset names before changing the 5x7 table.
- **USB resume.** In [usb_device.c](../firmware/src/usb_device.c), suspend and resume clear the active alternate setting. Incoming packets with a different alternate setting are rejected. Check a real suspend/resume trace for a new SET_INTERFACE or rejected packets. A hardware reset exercises a different path.
- **Controller readback.** In [peq_controller.html](../tools/Controller/peq_controller.html), loadState reads ten bands before refreshLibrary records the final preset revision. An OLED recall during the read can leave old bands on screen with a current revision. Test by changing presets while connecting. Compare revisions before and after the read and retry if they differ. Neither review finding has been reproduced on the board.
- **Source package.** Verify the tagged archive includes TinyUSB, the launcher, builder, controller, build instructions, GPL text and dependency notices. Exclude local reports, cached tools and firmware binaries.
- **Future binary package.** After resolving USB IDs, rebuild from the tag and verify discovery, playback and controls on both platforms. Include the UF2 checksum, matching source and applicable binary notices.
