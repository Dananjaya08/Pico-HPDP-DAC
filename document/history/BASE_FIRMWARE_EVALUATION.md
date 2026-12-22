# Base Firmware Evaluation

## Decision status

No base has been selected yet. The best feature match among the references is DSPi, but it does not provide the complete requested product as-is. In particular, selectable UAC1/UAC2 playback and an Android control app remain unverified or require work.

## Candidate comparison

| Candidate | What it contributes | Main gaps against this project |
| --- | --- | --- |
| WeebLabs/DSPi | RP2350 audio DSP platform; stereo USB input at 16/24-bit and 44.1/48/96 kHz; I2S output; 10-band PEQ; saved presets; broad DSP; documented USB vendor control protocol; Windows DSPi Console; OLED/button control-surface support. | Documented USB playback is UAC2. Its optional UAC1 function is a test-only audio capture/loopback, not UAC1 playback. No selectable UAC1/UAC2 playback is documented. Android app support is unconfirmed. GPL-3.0 license. Custom board build and pin plan need checking. |
| sh1ura/USB-DAC-with-interactive-Parametric-EQ | RP2350 support; four-button UI; editable biquad EQ; flash-saved settings; useful on-device workflow reference. It builds on Raspberry Pi Pico Playground's USB sound-card sample. | Uses a documented 2-inch LCD, not the project's OLED; little or no host-app/control-protocol support is documented; sound-card USB class/version and UAC1/UAC2 switching need source inspection. Its documented settings save reboots/stops audio. |
| td2sk/pico-dac2 | Small RP2350/Pico USB DAC example, UAC2, PCM5102A target, feedback endpoint, custom HID endpoint scaffold. | HID is placeholder only; no DSP, OLED/menu, or preset system. Still requires most product features to be built. |
| Current project | Proven bring-up for UAC2 at 44.1/48 kHz, PCM5102A output, OLED driver, and four-button input. | No PEQ or other DSP, no settings/presets, no real UI or command protocol, no 96 kHz, and current async-feedback branch has not been tested on hardware. |

## DSPi fit and adaptation notes

The DSPi README documents USB stereo input at 16/24-bit and 44.1/48/96 kHz, ten PEQ bands per channel, saved presets, I2S output, graphic SSD1306 OLED support, and configurable button bindings. Its USB vendor interface has a documented command set and notifications. Those features make it the closest match to the desired audio/DSP/UI architecture.

DSPi's default RP2350 I2S pins are output data GP6, BCK GP14, and LRCLK GP15. The project's OLED uses GP6/GP7, so those defaults conflict. DSPi supports runtime pin assignment; its BCK/LRCLK must remain adjacent. A mapping around the project's existing GP2/GP3/GP4 I2S wiring should be evaluated before any firmware merge. Buttons GP10-GP13 also overlap DSPi's optional default PDM, DAC-mute, ADAT, and MCK assignments; those functions should be disabled or moved before binding buttons.

DSPi reserves GPIO23-GPIO25 in runtime pin assignment. The Waveshare RP2350-Plus user LED is reported on GP25 from the board schematic, so do not assign GP25 as a generic custom output until DSPi's board LED/status handling is confirmed.

DSPi is GPL-3.0. Review the license obligations before distributing a modified firmware build. Its proprietary/host control protocol is documented, which is useful for implementing a custom Android client, but the existence of a compatible Android app is not established by the reviewed docs.

## Main unresolved product requirement

The user wants a selectable UAC1 or UAC2 playback mode. The current firmware and DSPi both document UAC2 playback, not user-selectable UAC1 playback. DSPi's optional UAC1 loopback feature is capture-only and intended for testing. This requirement needs a deliberate USB design and implementation estimate before selecting a base.

## Recommended evaluation order

1. Confirm the desired UAC1 meaning and host devices: UAC1 playback compatibility mode selected in device settings, with re-enumeration after switching.
2. Inspect DSPi's USB descriptors and firmware build support for the exact Waveshare RP2350-Plus 16 MB board.
3. Confirm whether the OLED/buttons can be configured through DSPi control surfaces without porting the current display/button drivers.
4. Compare the effort and license implications of extending DSPi against using the current UAC2/I2S bring-up and adding DSP.
5. Select a base only after those checks. Do not merge the current untested async-feedback implementation into a new base as an assumed audio solution.

## Sources reviewed

- DSPi README: https://github.com/WeebLabs/DSPi
- sh1ura USB DAC README: https://github.com/sh1ura/USB-DAC-with-interactive-Parametric-EQ
- pico-dac2 README: https://github.com/td2sk/pico-dac2
- Waveshare RP2350-Plus schematic: https://files.waveshare.com/wiki/RP2350-Plus/RP2350_Plus.pdf
