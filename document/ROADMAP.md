# Development roadmap

This roadmap records the user's current priorities. Items below are planned unless marked implemented; it does not claim they are already in firmware.

## Hardware check on 2026-12-20

- The user confirmed the OLED and host volume build worked on Windows after refreshing the WebHID page. Home screen controls and PEQ editing are documented in the [README](../README.md).
- Windows detected both HID interfaces and the CDC port. The compiled UF2 descriptor check confirmed EP2 IN/OUT for PEQ and EP5 IN for volume.
- Earlier idle logs showed about 0.55% Core 0 activity with no USB audio stream. Repeat with music playing, live PEQ edits and button input. Check for audio gaps, underruns, overruns and I2S stalls. Android host volume behavior remains unverified.

## PEQ and DSP work

- On 2026-12-21 the user still heard distortion with the revised limiter and 20 Ω IEMs connected to the line output. Repeat with the PCM5102A feeding a headphone amplifier, compare the same track at matched listening levels and check USB and DMA counters. Keep this open until the source of distortion is isolated.

- The stereo-linked limiter runs after width and balance and before PCM24 conversion. The stream fade follows the delay. At 44.1, 48, 88.2 and 96 kHz the delay is 44, 48, 88 and 96 frames respectively, including in bypass. Two adjacent peak windows cover the delay. Peaks requiring the current gain reduction restart a 26 ms hold to prevent gain recovery between bass peaks. A linked gain ramp attacks within lookahead and returns toward unity with a 100 ms time constant. The final sample guard handles live re-enabling.
- The +10 dB host stress test in `firmware/tests/limiter.c` measures residual RMS relative to the fitted sine after one second of settling. At 48 kHz the 40 Hz result dropped from 2.08482% to 0.00004% with the release hold. These digital results exclude the DAC and connected load. Retest music through a headphone amplifier.
- Host tests cover delay, linked gain, ceiling, release, meter windows, bypass and combined processing at all four rates. Check live sound, USB rate changes, Core 1 load, maximum IRQ time and underruns on the board before marking this stage verified.

- Crossfeed passed the listening test and was committed as `57390bc`. The next branch, `feature/bass-enhancement`, adds a separate bass control after PEQ and before crossfeed and width. A fixed +6 dB low shelf at 120 Hz with Q 0.707 blends with the dry signal over 128 frames. Core 0 computes the mix for each half-dB target at startup. Core 1 skips the filter at zero. This stays independent of PEQ bypass and defaults to off.
- Bass host tests cover all 13 settings, all four rates, EQ on and off, channel isolation and reset. Hardware listening and load checks are pending. Check the clipping warning and allow preamp headroom for combined boosts.

- Headphone crossfeed on `feature/headphone-crossfeed` uses a 700 Hz one-pole low-pass on the stereo difference after PEQ. Core 1 subtracts twice the mix times the filtered side from the side signal before applying width. It leaves mid unchanged. The 0–30% control ramps over 128 frames and starts at zero. Clear history on stream start, rate change and completed fade to off.
- Host tests in `firmware/tests/crossfeed.c` verified all four rates and EQ bypass states. At 30% with original width the opposite channel measured 29.7% amplitude at 100 Hz and about 2.8% at 8 kHz. Chrome passed simulated HID readback, rapid updates, reset and legacy controls.
- **Crossfeed working · 2026-12-21** — The user confirmed an audible difference on the DAC during the headphone listening test. CPU load appeared similar with crossfeed enabled. The exact processing cost has not been measured.

- The user reported that stereo width passed a listening test. With EQ bypassed and width at 150%, the reported CPU reading was about 7–8%. With PEQ enabled at the same width, the user observed a maximum of 26%. These are app readings. Compare 100% versus 150% at the same rate and EQ state before estimating width overhead.
- The user confirmed that bypass explained the flat red curve. Show an EQ BYPASSED label, dim the individual curves, keep the combined line at the preamp level during bypass and sync the app checkbox after OLED BACK toggles EQ.

- Stereo width on `feature/stereo-width` runs after the PEQ wet/dry mix and before PCM24 saturation. Core 1 ramps the side gain over 128 frames. Mid is (L + R) / 2 and side is (L - R) / 2. The outputs are mid plus and minus the scaled side. At 100% the matrix is skipped. At 150% opposite-phase signals gain up to 3.52 dB. Width remains active when EQ is bypassed.
- Follow the [controller instructions](../README.md#using-the-control-app-on-windows) for a listening test. Verify all four rates, rapid changes, reset to original stereo and reconnect readback on hardware.

- Implemented: ten-band PEQ supports peaking, low-shelf, high-shelf, low-pass, high-pass, band-pass, and all-pass filters with live HID control and OLED/button editing. All seven types use Q from 0.3 to 10. Band/global enable controls provide bypass.
- Preserve smooth live updates while changing filter type or parameters.

## Core ownership target

- Core 0: TinyUSB device stack, USB HID/CDC control handling, buttons, OLED, and app-facing status requests.
- Core 1: real-time audio path, I2S/DMA service, and per-sample DSP/PEQ.
- Core 0 publishes prepared settings at most once per DMA block. See [PEQ review](PEQ_REVIEW.md).
- Implemented in the current source: DMA audio/DSP is on Core 1 and TinyUSB/HID/control/UI is on Core 0. Verify sustained USB/audio/UI concurrency on hardware before treating the split as proven.

## Device telemetry for the app

- GET_STATUS estimates Core 0 time outside interrupt sleep, Core 1 foreground plus DMA interrupt work, and approximate chip temperature. Load updates every two seconds.
- Check the once-per-second COM line starting with `core0 timer=` during playback and pause. A zero timer flag means polling fallback. `waits` counts sleeps lasting at least one microsecond. `idle_us` measures sleep, `usb_us` covers TinyUSB, CDC and HID tasks, and `ui_us` covers buttons, OLED and PEQ publication. Interrupts can overlap the task timings. Logging and other work are outside those two task totals. Check stream activity with `usb_rx_bytes/s` and watch underruns, overruns and TX stalls.
- Implemented: the app polls telemetry every 2.5 seconds.
- Load values measure instrumented work time over a two-second window. They exclude some interrupt and polling overhead, so treat them as estimates rather than operating-system CPU utilization.
- The internal RP2350 ADC temperature reading is an approximate die temperature, not ambient temperature.
- Still needed: compare telemetry behavior against sustained hardware playback and decide whether the work counters should include more interrupt accounting.

## USB audio formats and board checks

- Stereo PCM16 and PCM24 support 44.1, 48, 88.2 and 96 kHz. The host chooses alternate 1 for packed PCM24, alternate 2 for PCM16 and alternate 0 for idle. EP1 OUT maxima are 582 and 388 bytes respectively. Both streaming settings use the same 4-byte feedback endpoint. PCM16 samples are scaled by 256 into signed PCM24 before the existing float DSP and 32-bit I2S path.
- Host conversion, display and DSP tests passed. For hardware validation, play each of the eight Windows formats at low volume through a line input. Switch bit depths at each rate and change rates at each depth. Check left/right order, level, EQ controls, volume keys and the USB input indicator. Use DAC Logs.cmd to confirm pcm_bits and i2s_rate. Check for rising usb_unexpected_pkt_sizes, underruns, overruns or txstall during steady playback.
- Nominal USB payload bytes per second at 44.1/48/88.2/96 kHz are 176400/192000/352800/384000 for 16-bit and 264600/288000/529200/576000 for 24-bit. Feedback can cause small variations.
- At 150 MHz, 48/96 kHz use fixed Q8 dividers 6250/3125. The 44.1/88.2 kHz clocks alternate between 6802 and 6803 or 3401 and 3402 respectively. Each 48-frame block gives Core 1 just 500 microseconds at 96 kHz. Check max_irq_us and listen for interruptions while dragging PEQ controls with all effects on.
- Host tests verify the average divider and a +6 dB 8 kHz peak after rate changes without resending PEQ settings.
- 16-bit playback reported working on hardware. Keep format switching in regression tests.

### Hardware playback results

Windows USB playback, 150 MHz system clock, firmware `9173728-dirty` before the high-rate commit. Neither run recorded new underruns, overruns, TX stalls, malformed packets, dropped CDC logs or USB gaps over 2 ms.

| Playback | Duration | Longest USB gap | Peak absolute feedback | DMA block budget |
| --- | ---: | ---: | ---: | ---: |
| 24-bit / 88.2 kHz | 30 s | 1021 us | 123 ppm | 544.2 us |
| 24-bit / 96 kHz | 300 s | 1205 us | 391 ppm | 500 us |

Both runs started and ended with a since-boot IRQ peak of 464 us. The tests cannot attribute that peak to a particular rate. The 96 kHz correction approached the 400 ppm limit. Check sustained feedback and live slider changes during a longer run. The logs do not establish DSP settings, analog quality or coverage of the two high-rate PCM16 formats.

## V2 candidate

- Evaluate 15-band PEQ at 96 kHz with all DSP active and live slider changes. Check worst-case DMA timing as well as average load. Keep V1 at 10 bands and include a version and band count in the preset format.

## Next steps

- Channel balance is on the development branch. Core 1 ramps the signed position over 128 frames after stereo processing and before linked limiting. Check left/right output, center reset, OLED to app synchronization and 96 kHz timing on hardware before merging.
- Design the OLED and controller preset screens together. Plan for named slots, a clear active preset and unsaved edits, save/recall, overwrite confirmation and restoring settings after power loss. Include balance with PEQ and the other DSP settings.


- The firmware now executes from SRAM. Verify continuity during flash writes when implementing preset storage.
