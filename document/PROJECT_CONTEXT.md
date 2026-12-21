# Pico HPDP DAC (High Performance Digital Processing) — Project Context

## Project goal

Build a low-cost USB DAC using a Waveshare RP2350-Plus development board with 16 MB flash, a PCM5102A I2S DAC, a small OLED, and four buttons. This file records the requirements and hardware details shared so far. It is a working project brief, not a claim that the firmware already implements these features.

## Requirements

- User-selectable USB Audio Class 1 or USB Audio Class 2. Changing modes is expected to stop audio and make the DAC disconnect and re-enumerate with the host.
- Stereo PCM at 16-bit and 24-bit, with sample rates of 44.1, 48, and 96 kHz.
- Audio and device control over the same USB connection.
- Ten-band parametric EQ.
- Saveable EQ presets selectable from the device display.
- Windows and Android apps for EQ, DSP, and other device controls.
- Additional DSP effects are undecided. Soundstage enhancement is one candidate.

## Hardware and wiring

### MCU board

- Waveshare RP2350-Plus, 16 MB flash variant.
- The onboard user LED is connected to GP25. Use GP25 for status indication and leave GP15 available. Confirm the exact board variant before relying on this assignment.

### PCM5102A DAC

I2S is generated using PIO0. Connections reported from the active firmware:

| PCM5102A pin | RP2350 GPIO | Notes |
| --- | --- | --- |
| BCK | GP2 | Bit clock; 3.072 MHz at 48 kHz |
| LRCK | GP3 | Word/left-right clock; 48 kHz or 44.1 kHz |
| DIN | GP4 | Serial audio data |
| SCK | GND | DAC internal PLL mode |
| FMT | GND | Standard I2S format |
| XSMT | 3.3 V | DAC unmuted |
| GND | GND | Common ground |

FLT and DEMP remain as configured on the previously working DAC module.

### OLED

SSD1306/SSD1315, 128 x 64, I2C1, address 0x3C, 400 kHz.

| OLED pin | RP2350 GPIO / rail | Notes |
| --- | --- | --- |
| SDA | GP6 | Internal pull-up enabled |
| SCL | GP7 | Internal pull-up enabled |
| VCC | 3.3 V | |
| GND | GND | |

### Buttons

All buttons are active-low with internal pull-ups. The other leg of each button connects to GND.

| Button | RP2350 GPIO |
| --- | --- |
| UP | GP10 |
| DOWN | GP11 |
| OK | GP12 |
| BACK | GP13 |

### Debug UART

| Function | RP2350 GPIO | Connection |
| --- | --- | --- |
| UART TX | GP0 | USB-UART adapter RX, 3.3 V TTL |
| UART RX | GP1 | USB-UART adapter TX, 3.3 V TTL |

Current `feature/peq` firmware sends diagnostics through its native USB CDC COM port and disables UART stdio. GP0/GP1 are not needed for firmware logs on this branch.
| GND | GND | Common ground |

Reported serial settings: 115200 baud, 8 data bits, no parity, 1 stop bit (115200 8N1).

### Indicator LED

- Use the onboard user LED on GP25 for status indication.
- GP15 was the previous optional external LED assignment and is no longer needed for that purpose.

## USB control concept

UAC2 playback, 64-byte Raw HID PEQ control, HID Consumer Control volume keys and CDC diagnostics share one USB connection. See [the packet layout](USB_HID_PROTOCOL.md).

The selected UAC mode should be stored persistently. Changing modes will normally require stopping the stream and USB re-enumeration so the host sees the selected audio descriptors.

## Repository context

- Earlier RP2350 prototype [pico-dac-](https://github.com/Dananjaya08/pico-dac-)
- Earlier ESP32-S3 project, abandoned after MCU limitations: https://github.com/Dananjaya08/HIFI-Dac
- Reference: https://github.com/td2sk/pico-dac2 — RP2040/RP2350 USB DAC example with UAC2, PCM5102A target, and a placeholder HID control interface.
- Reference: https://github.com/WeebLabs/DSPi — RP2040/RP2350 audio DSP firmware with USB audio, I2S output, 10-band PEQ, presets, and additional processing features.
- Reference: https://github.com/sh1ura/USB-DAC-with-interactive-Parametric-EQ — Pico-based USB DAC with physical controls, editable PEQ, and flash-saved settings; its documented display is an LCD.

The two owner repositories could not be inspected through the browser earlier. The active project's pin assignments and source file locations were supplied by the user via another agent. Verify the checked-out source before recording implementation status or changing firmware.

## Current known source references

The reported wiring information came from these active-project files:

- firmware/src/i2s_tone.c — PCM5102A I2S pins (lines 18–20)
- firmware/src/oled.h — OLED configuration (lines 10–13)
- firmware/src/buttons.h — button GPIOs (lines 7–10)
- firmware/src/main.c — previous optional indicator LED assignment (GP15, line 21)
- firmware/README.md — UART and indicator LED notes (lines 426–444)

These paths and line numbers were provided by the user via another agent and have not yet been verified in this workspace.

## Open decisions and next steps

1. Run sustained hardware playback with PEQ edits, CDC logging, buttons, OLED updates, and telemetry polling at once.
2. Check peaking and shelf response, shelf Q behavior, and smooth filter changes with listening and measurements.
3. Compare the two core work estimates and chip temperature with known operating conditions; adjust the estimates if needed.
4. Add flash-saved presets and define preset selection in the app and OLED UI.
5. Plan 16-bit playback and 96 kHz after the current audio/core architecture is stable.
6. Decide whether selectable UAC1 playback is still required and define its re-enumeration behavior.
7. Choose additional DSP effects after PEQ behavior is stable.

## Current development priorities

See [ROADMAP.md](ROADMAP.md) for the agreed follow-up items and implementation status. The current target and source use Core 0 for TinyUSB, control, OLED, and buttons, and Core 1 for real-time audio and DSP/PEQ. This architecture and the newly added filters/telemetry still need sustained hardware validation.

## Initial architecture sketch

~~~mermaid
flowchart LR
    Host[Windows or Android host]
    USB[USB connection: audio plus control]
    Core0[Core 0: TinyUSB, control, OLED, buttons]
    Core1[Core 1: audio, DSP, PEQ]
    I2S[I2S via PIO0: GP2, GP3, GP4]
    DAC[PCM5102A]
    UI[128 x 64 OLED: I2C1 GP6/GP7]
    Buttons[Four buttons: GP10-GP13]
    Flash[16 MB onboard flash: firmware and settings/presets]

    Host <--> USB
    USB <--> Core0
    Core0 <--> Core1
    Core1 --> DSP[DSP: gain, 10-band PEQ, selected effects] --> I2S --> DAC
    Core0 <--> UI
    Buttons --> Core0
    Core0 <--> Flash
~~~
