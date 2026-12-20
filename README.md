# Pico DAC v1

Firmware for the Waveshare RP2350-Plus 16 MB, PCM5102A, OLED, and four-button USB DAC.

## Baseline

The initial baseline is the locally copied UAC2 prototype in firmware/. It preserves the existing GPIO wiring, uses the Waveshare onboard LED on GP25, and currently exposes stereo 24-bit playback at 44.1 and 48 kHz. A brief user hardware check confirmed startup and OLED output. It has not had a long-duration stability test.

DSP, 96 kHz, presets, product menus, and host-app control are not implemented yet. UART output has not been directly confirmed on the latest image.

## Build

Use Pico SDK 2.3.1, the ARM Cortex-M33 toolchain, CMake, Ninja, picotool, and pioasm. Configure for the Waveshare RP2350-Plus 16 MB board:

    cmake -S firmware -B firmware/build -G Ninja -DPICO_BOARD=waveshare_rp2350_plus_16mb -DPICO_PLATFORM=rp2350-arm-s -DPICO_COMPILER=pico_arm_cortex_m33_gcc
    cmake --build firmware/build

The generated UF2 is firmware/build/pico_dac_stage3a.uf2.

## Git workflow

- main holds the known baseline.
- Create feature branches for firmware work, starting with feature/peq.
- Keep generated build output and the old copied project out of this repository.

## PEQ development

Branch feature/peq adds a 10-band peaking EQ, OLED/button editor, and newline JSON control over the USB CDC interface. A small Tkinter controller is available in `peq_controller.py`; setup and protocol details are in `document/CDC_PEQ_PROTOCOL.md`. Settings are currently RAM-only. The firmware and controller have not yet been tested together on hardware. The main branch remains the brief-tested UAC2 baseline.
