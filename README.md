# Pico DAC v1

Firmware for the Waveshare RP2350-Plus 16 MB, PCM5102A, OLED, and four-button USB DAC.

## Using the control app on Windows

1. Plug in the DAC, select it as your sound output and start at low volume.
2. In the project folder run `py peq_controller.py` or `python peq_controller.py`. Leave the terminal open. Open [the controller](http://127.0.0.1:8765/peq_controller.html) in Chrome or Edge if needed.
3. After updating the firmware or app, press **Ctrl+F5**. Click **Connect HID**, select **Pico DAC USB audio development**, and wait for the ten bands to load. The COM port is only for diagnostics.
4. Play a stereo track. Set **Preamp** to -4 dB for a flat EQ width test. Move **Stereo width** to 115% and compare with **Reset width** at 100%. At 0% both channels play their average. A disabled slider after connecting means the firmware lacks width support.
5. Drag a numbered graph point horizontally for frequency and vertically for gain. Scroll over it for Q. The band cards allow precise values. Try **Peak** first. Low-pass and high-pass affect the entire track and can make it very quiet.
6. Watch the clipping warning and reduce preamp when boosting. The graph shows EQ and preamp. The warning also accounts for the maximum extra gain from widening. It cannot detect actual clipped samples.
7. With headphones, set width to 100% and play a recording with a guitar or drums far to one side. Try **Headphone crossfeed** at 15%, then compare with **Crossfeed off**. The opposite ear should hear a little of the low frequencies. Centered vocals should stay centered. Width at 0% already gives mono.
8. Changes apply live. **EQ enabled** and **Flat EQ** leave preamp, width and crossfeed alone. Use **0 dB**, **Reset width** and **Crossfeed off** to reset them separately. Disconnecting keeps settings until reboot. Crossfeed defaults to off and is disabled in the app on older firmware.

## Baseline

The initial baseline is the locally copied UAC2 prototype in firmware/. It preserves the existing GPIO wiring, uses the Waveshare onboard LED on GP25, and currently exposes stereo 24-bit playback at 44.1 and 48 kHz. A brief user hardware check confirmed startup and OLED output. It has not had a long-duration stability test.

The `feature/peq` branch adds ten selectable peaking, low-shelf, high-shelf, low-pass, high-pass, band-pass, and all-pass EQ bands, OLED/button editing, live Raw HID control, and app telemetry. Presets, 16-bit playback, and 96 kHz playback remain future work. Firmware diagnostics are sent through the USB CDC COM port; UART stdio is disabled.

## OLED and host volume

The `feature/oled-host-volume` branch builds on checkpoint `e567a64`. The user confirmed operation on Windows on 2026-12-20 after refreshing the controller page. If a tab was open during flashing, press **Ctrl+F5** before reconnecting so the browser loads the updated HID filter.

## Playback level

The home screen shows the configured sample rate, USB stream state, bit depth, PEQ status and preamp. UP and DOWN send one host volume key per tap. The brief HOST VOL indicator shows the requested direction. The host chooses which output changes and may ignore the key. No host percentage is available. USB BUSY means the press could not be sent. BACK toggles PEQ on the home screen.

Press OK to open the editor. OK cycles the highlighted field, UP and DOWN change it, and BACK returns home. Gain is skipped for filters without gain.

The fixed -20 dB cut has been removed. Lower the host or amplifier volume before first playback. The stereo preamp starts at 0 dB after each reboot. Adjust it from -24 to +12 dB in 0.1 dB steps using the WebHID slider or press OK until PRE is selected and use UP/DOWN. Set -20 dB for the previous playback level.

Core 1 ramps gain over 128 streamed frames before the filters. EQ bypass and Flat EQ preserve the preamp. The 0 dB button resets it. The graph estimates clipping risk from the combined response. Full-scale peaks can clip with positive gain. There is no automatic limiter.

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

Branch feature/peq adds seven filter types, OLED/button editing, a 64-byte Raw HID control interface, and telemetry polling. Core 0 runs TinyUSB and control/UI work; Core 1 runs the I2S DMA path and per-sample DSP. Core 0 prepares both sample rates and publishes complete coefficient banks. Core 1 consumes them at DMA block boundaries. See [PEQ review](document/PEQ_REVIEW.md) for numerical results and board checks. The interactive WebHID controller is `peq_controller.html`; run `py peq_controller.py` to serve it on localhost. CDC carries firmware diagnostics. Packet format and a browser smoke test are documented in `document/USB_HID_PROTOCOL.md`. Settings are currently RAM-only. The dual-core build has passed a brief hardware check. Sustained playback under concurrent control and display updates remains to be tested. See `document/ROADMAP.md` for remaining work. The main branch remains the brief-tested UAC2 baseline.
