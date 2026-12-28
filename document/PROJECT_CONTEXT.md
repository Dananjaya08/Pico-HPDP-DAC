# Pico HPDP DAC (High Performance Digital Processing) — Project Context

## Project goal

Build a low-cost USB DAC using a Waveshare RP2350-Plus development board with 16 MB flash, a PCM5102A I2S DAC, a small OLED, and four buttons. See the [V1 checkpoint](ROADMAP.md) for hardware results and remaining work.

## Development checkpoint, 2026-12-28

On `feature/v1.5-diagnostics` the project board returned to slot A, build `2e334e1` (CRC `5C09FD1F`), after the controlled watchdog test. Slot B contains the attempted trial and is available for the next normal update. Both logs were off at handoff. The firmware version label still reads v1.2.0-dev. Use **Info** to identify the installed Git revision independently of the source branch.

The [A/B test record](AB-UPDATES.md) covers browser and native installation, the watchdog trial and the limits of preset verification. The [v1.5 checklist](ROADMAP.md#v15-diagnostics-plan) tracks remaining hardware checks. Start the Windows stream investigation with Spotify alone in shared mode. Background game audio was a possible confounder during the last session.

## V1 scope

- UAC2 stereo playback with 16-bit and 24-bit PCM at 44.1, 48, 88.2 and 96 kHz.
- Audio, Raw HID control, host media keys and USB CDC diagnostics on one cable. GP0 mirrors the logs for Android testing.
- Ten-band PEQ, preamp, bass boost, crossfeed, width, balance, limiter and temporary Direct Mode.
- Eight factory and ten user presets, background saves, OLED menus, four buttons and a WebHID controller.
- Native Windows and Android companion apps are planned for V2. UAC1 is deferred.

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
| GP1 | Unused | Leave adapter TX and adapter power disconnected |
| GND | GND | Common ground |

The V1 firmware mirrors USB CDC diagnostics to UART0 TX on GP0 at 115200 8N1. Only the optional external serial monitor needs this connection.

Reported serial settings: 115200 baud, 8 data bits, no parity, 1 stop bit (115200 8N1).

### Indicator LED

- Use the onboard user LED on GP25 for status indication.
- GP15 was the previous optional external LED assignment and is no longer needed for that purpose.

## USB control concept

UAC2 playback, 64-byte Raw HID PEQ control, HID Consumer Control volume keys and CDC diagnostics share one USB connection. See [the packet layout](USB_HID_PROTOCOL.md).

Direct Mode changes the audio path without changing the USB device or its sample format.

## Repository context

- Earlier RP2350 prototype [pico-dac-](https://github.com/Dananjaya08/pico-dac-)
- Earlier ESP32-S3 project, abandoned after MCU limitations: https://github.com/Dananjaya08/HIFI-Dac
- Reference: https://github.com/td2sk/pico-dac2 — RP2040/RP2350 USB DAC example with UAC2, PCM5102A target, and a placeholder HID control interface.
- Reference: https://github.com/WeebLabs/DSPi — RP2040/RP2350 audio DSP firmware with USB audio, I2S output, 10-band PEQ, presets, and additional processing features.
- Reference: https://github.com/sh1ura/USB-DAC-with-interactive-Parametric-EQ — Pico-based USB DAC with physical controls, editable PEQ, and flash-saved settings; its documented display is an LCD.

## Firmware map

- [USB and control](../firmware/src/usb_device.c) receives audio, handles HID commands and sends diagnostics.
- [Audio and DMA](../firmware/src/i2s_tone.c) owns the output pins, buffer scheduling and rate changes.
- [Direct Mode](../firmware/src/direct.c) switches routes and compares received PCM with DMA words.
- [Presets](../firmware/src/presets.c) manages snapshots and [flash storage](../firmware/src/preset_flash.c).
- [OLED menus](../firmware/src/oled_ui.c) handle [buttons](../firmware/src/buttons.h) and drive the [display](../firmware/src/oled.h).
- [Main loop](../firmware/src/main.c) starts both cores, controls GP25 and reports telemetry.

## System architecture

[Interactive diagram](images/micin-system-map.html) (download and open locally) | [Printable PDF](images/micin-system-map.pdf) | [Editable SVG](images/micin-system-map.svg)

![Boot, USB audio and DSP routes, controls, preset writes and hardware tests](images/micin-system-map.png)

## Audio block safety

Core 0 publishes one snapshot containing EQ, preamp, stereo processing and limiter settings. Core 1 takes it at a 48-frame boundary. Edits coalesce while a snapshot is waiting. Scalar changes preserve any ongoing coefficient ramp.

One DMA channel streams to PIO. A second channel reloads its read address from a single pointer. Core 1 points this at silence during rendering and publishes a completed buffer before PCM comparison. Three rotating buffers keep recent publications intact. An extended delay before interrupt entry can repeat the last buffer.

Timed USB and UART reports show the following values.

- `dma_late` counts detected reloads during rendering. Any increase fails playback. Interrupts can coalesce, so this is a lower bound.
- `dsp_config_swaps` counts snapshots consumed during the test. Several edits may share one snapshot.
- `irq_peak_us` uses the firmware's `max_irq_us` since boot. The tool estimates `audio_headroom_us` by subtracting this peak from the current block duration. This excludes interrupt entry latency and may include a peak at another rate.

Use the [V1 checklist](V1%20Test%20Checklist.txt) for hardware verification.

### Rapid PEQ changes at 96 kHz

The December 24 Windows run recorded six late reloads before the timed baseline and one more about 82 seconds into the five-minute interval. The 511 microsecond IRQ peak was already present at baseline. The log cannot identify the cause of the later reported bass distortion.

The revised firmware interpolates small single-band adjustments while retaining filter history. Large or multi-band changes fade the affected bands individually through unity, replace their coefficients and clear their delay state at zero wet mix, then fade them back in. Each leg takes 128 frames. A filter cut can briefly let more signal through during an edit.

The host regression in `firmware/tests/peq_rates.c` uses a 40 Hz sine at 10% full scale and alternates 500 Hz at -12 dB and 30 Hz at +12 dB every 8 ms. Peak before limiting dropped from 1.1662 to 0.1877 full scale. This synthetic test does not measure DMA deadlines or analog output.

Windows retest on 2026-12-24 at 01:55 passed all 300 seconds at 24-bit / 96 kHz. The tool recorded 5,950 DSP configuration swaps, zero late reloads, zero audio errors and no USB gaps over 2 ms. Peak IRQ duration rose from 388 to 443 microseconds against a 500 microsecond budget. The listener reported no distortion or freezes.

### Windows reset recovery

On 2026-12-24 at 20:58, one hardware RESET during 24-bit / 96 kHz playback with DSP active passed the Windows USB recovery test. COM14 reconnected automatically and board uptime restarted. USB audio, DMA and non-silent PCM reference counters advanced for five consecutive intervals. The listener confirmed that music resumed without touching the player, changing output or unplugging USB. The earlier intermittent silent startup was not reproduced in this run.

Run the test from the launcher with Windows / USB (2), then Reset recovery (8).
