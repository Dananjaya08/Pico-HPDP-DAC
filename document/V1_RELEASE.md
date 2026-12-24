# Pico HPDP DAC v1.0.0

Build a stereo USB DAC with a Waveshare RP2350-Plus 16 MB, a PCM5102A, a 128x64 OLED and four buttons. The board processes audio locally, so you can close the controller and keep listening.

## Build and listen

This is a **source-only release**. The USB identifiers are temporary development values. No prebuilt UF2 is distributed.

1. Download **Source code (zip)** from the GitHub release and extract the full archive.
2. On Windows x64 with Python 3.12 or newer on PATH, open **00 - START HERE - DAC Tests.cmd** and choose **9**. Missing build tools download once, up to 395 MB. Wait for **BUILD OK**.
3. Check the [wiring](../README.md#hardware-and-wiring). Turn the amplifier down before connecting the board. The firmware plays a startup test tone. Use a line input or a headphone amplifier with the PCM5102A.
4. Hold **BOOT** while connecting USB and copy the locally built **tools/Firmware/Pico HPDP DAC.uf2** to the bootloader drive. Choose **1** in the launcher to open the [WebHID controller](../README.md#using-the-control-app-on-windows) in desktop Chrome or Edge.

## Features

- UAC2 stereo playback at 16 or 24 bits and 44.1, 48, 88.2 or 96 kHz.
- Ten-band parametric EQ with seven filter types, preamp, bass boost, stereo width, crossfeed, channel balance and a linked stereo limiter.
- Eight factory presets and ten user slots, with live saving and OLED recall.
- Direct Mode bypasses the entire DSP chain. EQ bypass skips only the ten EQ bands.
- Host volume and track buttons, USB HID control, USB serial logs and UART diagnostics.

## Final review

- Replaced the legacy font with the printable ASCII subset of Adafruit GFX, preserving the 6 by 8 pixel character cell. See [third-party notices](THIRD_PARTY.md).
- Preserved the selected audio format during USB suspend so playback can resume without another interface selection. Closing the stream or disconnecting still clears the selection.
- The controller now checks the preset revision while reading bands and names for display or JSON export. It makes up to three attempts before asking the user to pause edits.

## Test coverage and limits

Earlier board builds passed the Windows five-minute 24/96 DSP test, automatic playback recovery after RESET, and a 30-second Android 24/96 playback test. Windows Direct Mode matched 960,000 steady stereo frames from USB input to DMA memory. This check excludes host processing, physical I2S and analog output.

The final USB resume and controller fixes passed simulated tests. The [hardware follow-up](V1%20Test%20Checklist.txt) covers host sleep and wake, OLED font rendering and preset changes during WebHID readback. Those checks are still pending on the final build.

Earlier Android format changes recorded three underruns. Sustained Android screen-off playback and the Windows 30-minute run remain unverified. See the [test history](ROADMAP.md) and [GPL-3.0-only license](../LICENSE).
