# Firmware Assessment — Active RP2350 Project

## Source and confidence

This assessment summarizes the read-only report supplied by the user's Agy agent. Paths and line references below point to the local project at E:\vibe code\pico dac; those files have not yet been copied into this workspace for direct verification. Distinguish code findings from README claims and user-reported hardware tests.

The sections through “Source locations cited by Agy” preserve the original assessment of the baseline snapshot. The current feature-branch changes and build status are recorded in “PEQ implementation on feature/peq” below.

## Overview

- Board target: Waveshare RP2350-Plus 16 MB, RP2350 ARM Cortex-M33, Pico SDK 2.3.1, TinyUSB 0.21.0 (vendored). See firmware/CMakeLists.txt and firmware/README.md.
- Build: CMake/Ninja; firmware entry point firmware/src/main.c. Bare-metal, single-core superloop.
- Current build target name: pico_dac_stage3a.

## Implemented

### USB audio and audio path

- TinyUSB Full-Speed USB device with UAC2 playback, stereo packed 24-bit PCM, and CDC-ACM. Firmware advertises 44.1 and 48 kHz only.
- Active async-feedback branch includes asynchronous ISO OUT and explicit feedback ISO IN. That branch's feedback correction has a documented local bug fix but has not been tested on hardware.
- Incoming packets are decoded to signed 32-bit stereo frames and placed in a 4096-frame SPSC ring buffer.
- DMA consumes 48-frame blocks and feeds PIO0 I2S to the PCM5102A. The current engine is locked to a 150 MHz system clock and has custom dividers/dithering for 44.1/48 kHz.
- The original prototype had a fixed -20 dB cut. The current PEQ branch replaces it with a variable preamp and retains the fades.
- CDC currently echoes received data; no command protocol or USB volume/mute feature is implemented.
- Temporary VID/PID: 0xCAFE:0xDACC.

### OLED and buttons

- OLED driver supports SSD1306/SSD1315 128x64 over I2C1, address 0x3C, with a static framebuffer and incremental dirty-page flushing.
- Current OLED UI is a bring-up status screen; there is no settings or preset menu.
- Four active-low buttons use GP10-GP13, internal pull-ups, and 20 ms debounce. Events are logged to UART; no menu actions exist.
- OLED flush can block the main loop for about 3.5 ms per page, so USB/audio concurrency needs a long-duration test.

### Storage and controls

- RP2350 firmware has no persistent preset/settings implementation.
- No HID interface is enabled. No JSON CDC parser is implemented.
- UART reports telemetry once per second.

## Hardware assignments reported

| Function | Pins |
| --- | --- |
| PCM5102A I2S via PIO0 | BCK GP2, LRCK GP3, DIN GP4 |
| OLED I2C1 | SDA GP6, SCL GP7 |
| Buttons | UP GP10, DOWN GP11, OK GP12, BACK GP13 |
| UART0 115200 8N1 | TX GP0, RX GP1 |
| Previous external indicator LED | GP15 |

BCK GP2 and LRCK GP3 must remain consecutive for the current side-set PIO implementation. I2S channel ordering and LRCLK phase must be checked if reusing sample packing code with a different PIO program.

The active board is expected to have an onboard user LED on GP25 per the Waveshare RP2350-Plus schematic. The Agy report did not verify the SDK board definition or board LED behavior. DSPi reserves GPIO23-GPIO25 in its runtime pin configuration; confirm how its board LED/status handling works before assigning GP25 in an adaptation.

## Build and test status from agent report

- Documented build command targets the async-feedback branch and reports a successful build with zero warnings/errors. This was not rerun during the report.
- Hardware tests reported: UAC2 device enumeration and CDC echo; visible 44.1/48 kHz formats; I2S test tone heard with corrected L/R order; OLED rendered; all four buttons produced clean press/release events.
- The adaptive audio branch reportedly ran about 179/181 seconds without underrun/overrun/txstall but had ring drift around -119 ppm.
- The current async-feedback branch is explicitly not hardware-tested.
- No 88.2/96 kHz, DSP, app control, preset storage, or complete UI has been implemented.

## Reuse assessment

Potentially portable modules:

- firmware/src/oled.c and oled.h: SSD1306/SSD1315 display driver.
- firmware/src/buttons.c and buttons.h: debounced four-button driver; replace logging with callbacks/events.
- firmware/src/audio_ring.c and audio_ring.h: lock-free SPSC ring buffer.
- firmware/src/i2s_audio.c and i2s_audio.h: sample scaling/fade/packing helpers, after verifying channel order against the destination I2S implementation.
- tools/logger.py and tools/summarize_log.py.

Likely poor porting targets:

- firmware/src/i2s_tone.c and related tone/config files combine the test tone, current DMA/PIO pipeline, and 150 MHz-specific clock/rate logic.
- firmware/src/usb_device.c and USB descriptors are tightly coupled to the current ring buffer, 48 kHz packet sizes, temporary VID/PID, and unverified feedback implementation.
- firmware/src/oled_ui.c is only a bring-up screen.

## Risks when choosing a new base

- Stereo 24-bit at 96 kHz requires larger USB packet buffers and compatible descriptors than this project currently has.
- The OLED's synchronous flush can starve work in a single-core superloop if USB servicing is not scheduled appropriately.
- Preserve GP2/GP3 adjacency if retaining the existing side-set I2S program.
- This project's hardware results are useful, but do not prove the latest async-feedback branch is stable.

## Source locations cited by Agy

- firmware/CMakeLists.txt
- firmware/tusb_config.h
- firmware/src/main.c
- firmware/src/usb_device.c
- firmware/src/usb_descriptors.c
- firmware/src/usb_descriptors.h
- firmware/src/audio_ring.c and audio_ring.h
- firmware/src/i2s_tone.c, i2s_tone.pio, i2s_tone_config.h
- firmware/src/i2s_audio.c and i2s_audio.h
- firmware/src/oled.c and oled.h
- firmware/src/oled_ui.c and oled_ui.h
- firmware/src/buttons.c and buttons.h
- firmware/README.md
- docs/HANDOVER.md
- docs/ASYNC_SINK_USB_BANDWIDTH.md
- docs/PROGRESS.md

## Direct inspection of the copied workspace

The original project was inspected read-only. Its local copy now lives under archive/old pico project.

- This copy has no root AGENTS.md, README.md, or .git directory. Git status and commit/branch identity cannot be checked here. Treat it as a source snapshot; do not assume it represents a particular current branch.
- The copy includes generated firmware/build outputs and vendored TinyUSB, so a recursive file listing is noisy. No files were changed during this inspection.
- The available log filenames are logs/async_test_441k.txt and logs/async_test_48k.txt. The inspected log lines identify the firmware as a130474. The handover refers to later runs named win_441khz.txt / win_48khz.txt and to firmware IDs 95db8bf-dirty / b0dc9d7-dirty; those named logs are not present in this copy. Do not attribute the included async_test logs to the later feedback-fix build without additional provenance.
- The copied Windows app is documented in windows-app/SOURCE.md as unmodified source from the earlier HIFI-Dac ESP32 project. Its protocol client sends JSON CDC commands such as get_state, set_peq, and preset operations; it expects 15 PEQ bands and the app's device discovery still filters the legacy VID/PID 303A:8104. Current Pico firmware CDC only echoes received data, so this app is not presently compatible without protocol and device-ID changes.
- docs/PROTOCOL.md describes the legacy application protocol and ESP32 NVS behavior. It can inform a future protocol, but its 15-band schema and persistence details do not directly match the current 10-band RP2350 requirement.
- The direct source inspection supports Agy's distinction between implemented Pico code and legacy documentation. Branch state, exact commit for the copied files, and reproducibility of the logs remain unknown.

## Build result for the new product firmware copy

Built from E:\vibe code\tool\app\bin\pico dac v1\firmware using the installed Pico SDK 2.3.1, board waveshare_rp2350_plus_16mb, RP2350 ARM Cortex-M33, GCC 15.2.1, CMake 4.3.4, and Ninja 1.13.2.

- CMake configure: succeeded.
- Firmware compile/link: succeeded, 101 Ninja steps.
- UF2: firmware/build/pico_dac_stage3a.uf2, 93,696 bytes.
- ELF: firmware/build/pico_dac_stage3a.elf, 856,580 bytes.
- Indicator GPIO in this copied build: GP25 (Waveshare onboard user LED).
- This image has not been flashed or tested on hardware. It remains the UAC2 44.1/48 kHz prototype; it does not yet implement 96 kHz, PEQ, presets, app control, or a product settings menu.
- No automated tests were run as part of this compile request.

## User hardware check

After flashing firmware/build/pico_dac_stage3a.uf2, the user reported that it worked and the OLED display appeared during a test lasting a few seconds. This is a brief user-reported hardware check, not a long-duration stability test. UART logging was assumed to work but was not directly checked or confirmed.

## PEQ implementation on feature/peq

The current uncommitted feature branch adds a ten-band RBJ peaking-biquad engine in firmware/src/peq.c. Default center frequencies are 31.25, 62.5, 125, 250, 500, 1000, 2000, 4000, 8000, and 16000 Hz; default gain is 0 dB and Q is 1.0. The OLED and four buttons edit band, frequency, gain, Q, and per-band enable. BACK toggles global EQ bypass. Supported gain range is -12 to +12 dB and Q range is 0.3 to 10; frequency must remain below 49% of the active sample rate.

The EQ is inserted in the USB-to-I2S DMA path after the existing output attenuation/fade. Coefficients are recalculated when the active sample rate changes. EQ settings currently exist only in RAM; presets and flash persistence are not implemented.

Raw HID now carries the live PEQ protocol in fixed 64-byte reports on EP2 IN/OUT. Core 0 queues commands to Core 1; Core 1 applies edits and publishes double-buffered biquad coefficients. Core 0 crossfades coefficient and bypass changes over 128 audio frames. CDC remains on remapped endpoints for debug and rejects PEQ commands. `peq_controller.html` is the WebHID app and `peq_controller.py` launches it from localhost. The packet format and browser smoke test are documented in `document/USB_HID_PROTOCOL.md`.

This feature branch compiled successfully but has not been flashed. The only hardware-tested image remains the baseline commit on main.

## Current Raw HID feature build result

- Branch: feature/peq, based on baseline commit d1a84ae.
- CMake configure and Ninja compile/link completed for the Waveshare RP2350-Plus 16 MB target using Pico SDK 2.3.1 and GCC 15.2.1.
- The HID descriptor, Core 0 to Core 1 command handoff, double-buffered coefficient updates, and WebHID controller compiled successfully with Pico SDK 2.3.1.
- Current UF2: firmware/build/pico_dac_stage3a.uf2 (115,712 bytes). Current ELF: firmware/build/pico_dac_stage3a.elf (1,002,984 bytes).
- The HID build has not been flashed or tested on hardware. No 96 kHz support was added; UAC2 remains at 44.1 and 48 kHz.
