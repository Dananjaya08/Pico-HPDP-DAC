# Development roadmap

## v1.1.0 - OLED menu and clip indicator

On 2026-12-27 the user accepted the OLED menu and confirmed the limiter and PCM CLIP warning worked during playback with the Aeri Audio CMOY and Kefine Loric. The warning appeared with the limiter disabled and cleared with it enabled. This listening check did not measure analog distortion. The tested development build used the v1.1.0-dev label.

- Press OK at home to open the menu. UP then OK opens Info. Home volume taps and 0.8-second track holds remain available. Tracks also supports short presses.
- The web controller polls the PCM24 clamp counter through the existing limiter report. A two-second warning indicates new clamped samples. The EQ graph still estimates risk. See the [HID layout](USB_HID_PROTOCOL.md).
- Host tests cover navigation, wake, media keys, PCM endpoints and overflows, limiter behavior at four rates, and controller compatibility with older firmware.

### Next milestone, v1.2

Reduce Core 1 processing time at 96 kHz. Compare identical ten-band DSP settings and rapid edits against v1.1.0. Record peak IRQ time, late DMA reloads, audio errors and average load. The 48-frame budget is 500 microseconds. Keep expanded PEQ for V2 and configurable logging for v1.5.

The first v1.2.0-dev candidate moves the fade checks outside the ten-band loop during steady playback and single-band coefficient ramps. A host comparison against d848e7e produced identical float output for 384,000 stereo frames across the four rates with edits, bypass and preset-like changes. The first hardware runs below establish steady playback stability. A matched timing comparison remains open.

#### Windows 24-bit / 96 kHz, 2026-12-27

Both USB reports passed 300 seconds with zero new audio errors, late DMA reloads, gaps over 2 ms or CDC queue drops. Both logged 150 MHz, preset ID 8, preset flags 0, preamp -4.0 dB and Direct off throughout the measured interval. The logs do not contain the full filter settings or average Core 1 load.

| Report time | Revision | Peak since boot, start to end | DSP swaps, start to end | Longest USB gap |
| --- | --- | --- | --- | --- |
| 02-41-33 | d848e7e | 483 to 483 us | 417 to 417 | 1418 us |
| 02-47-59 | ce31ee5 | 366 to 366 us | 2 to 2 | 1443 us |

Both peaks predate the timed windows. Different pre-test activity confounds the 117 us difference. Neither run exercised live edits during the measurement. For a matched follow-up, reboot each build with the same saved preset, start the test before editing, then drag the same band gain repeatedly during the last minute. Record steady Core 1 load, verify nonzero swap deltas and compare late reloads and audio errors. Treat unchanged boot peaks as upper bounds.

#### Live DSP edits at 96 kHz, 2026-12-27

The 02-56-23 Windows USB report passed 30 seconds on ce31ee5 at 24-bit/96 kHz, 150 MHz, preset ID 8, preamp -4 dB and Direct off. DSP swaps rose from 4 to 2,581 with activity in every one-second interval (2 to 128 swaps, mean 85.9 per second). The IRQ peak rose from 377 to 422 us in the first second and reached 425 us by second three. It stayed there through the end, leaving 75 us (15%) of the 500 us block budget at the observed peak.

No new underruns, overruns, TX stalls, unexpected packets, late DMA reloads, CDC queue drops or USB gaps over 2 ms. Longest gap 1,052 us. This verifies the candidate under live edits for this run. A matched v1.1.0 stress run would be needed to quantify a speedup. The highest controller readings the user observed were 70% on Core 1 and 16% on Core 0. Each reading averages work over roughly two seconds. The separate 425 us IRQ peak used 85% of one block budget. Whole-run average loads and audible quality were not recorded.

#### Measured DSP baseline, 2026-12-27

The 03-11-54 Windows USB test on f852694 passed at 24/96. Reprocessing iterations 89 (baseline) through 119 of the raw log recovered all 30 one-second windows. Restart the toolbox after updating its Python code. Firmware logs the new fields even when an older launcher omits them from the summary.

| Phase | Seconds | Core 1 mean | IRQ peak | Margin against 500 us |
| --- | ---: | ---: | ---: | ---: |
| No swaps | 15 | 69.9% | 367 us | 133 us |
| Live edits | 15 | 70.9% | 430 us | 70 us |

Core 0 averaged 14.3% and peaked at 17%. Core 1 averaged 70.4% and peaked at 71%. Mean IRQ duration was 354.0 us. There were 1,682 swaps, zero PCM24 clamps, zero late reloads, no audio errors and no USB gaps over 2 ms. Preset 8, Direct off, EQ on, ten bands enabled, -4 dB preamp, +6 dB bass, 30% crossfeed, 150% width, centered balance and limiter on. Enabled band count does not establish how many filters had non-unity coefficients. Profile steady-state processing for average load and transitions for peak latency.

#### Block PEQ candidate

For full 48-frame DMA buffers, each biquad processes the whole block before the next band. Unchanged bands reuse coefficients and delay state in registers. Ramps and fades retain per-sample updates. EQ bypass transitions, preamp ramps and partial buffers retain scalar processing. The input and float scratch arrays use 1,152 bytes of SRAM. Block size, 150 MHz clock, limiter lookahead, USB formats and I2S slot order are unchanged.

The host regression in firmware/tests/peq_rates.c compares 384,000 stereo frames before limiting across all four rates. A separate host run compared 384,000 packed stereo frames against f852694 through edits, limiting, bypass and Direct switches with identical results. The Direct test exercises the block path across all eight formats. These checks do not measure RP2350 timing or physical output.

The 03-33-10 USB test on 2026-12-27 passed on 8255caf at 24/96 for 30 seconds. The firmware recorded 1,005 swaps, zero new audio errors, late DMA reloads, PCM clamps, CDC drops or USB gaps over 2 ms. Both logs show the same 150 MHz clock and reported DSP settings listed above. They do not capture individual filter values or identical slider movements.

| Measurement | f852694 | 8255caf |
| --- | ---: | ---: |
| No swaps, intervals | 15 | 19 |
| No swaps, Core 1 mean | 69.9% | 56.2% |
| No swaps, peak IRQ | 367 us | 296 us |
| With swaps, intervals | 15 | 11 |
| With swaps, Core 1 mean | 70.9% | 57.1% |
| With swaps, peak IRQ | 430 us | 330 us |
| Run mean IRQ | 354.0 us | 284.6 us |
| Run margin at peak | 70 us (14%) | 170 us (34%) |

For intervals with at least 100 swaps, mean IRQ duration fell from 356.5 us (13 intervals) to 288.5 us (7 intervals). The 358 us boot peak predates the candidate test. The measured peak met the sub-400 us goal. Steady load remains 1.2 percentage points above 55%. The next check is audible continuity during PEQ edits, preset changes and Direct switching.

#### Automated DSP benchmark

Use [toolbox option 10](../README.md#automatic-dsp-benchmark-on-windows) with 8255caf or another build supporting performance telemetry. Compare the same 24/96 track across builds. The local Windows tool uses Raw HID to set temporary controls and USB serial to record 12 stages, including automatic edits. It saves a local recovery snapshot and verifies restoration. No extra firmware interface is needed.

Both durations, cancellation and unplug recovery have simulated coverage. Chrome and launcher shutdown were checked locally.

The first hardware Full run (2026-12-28 02-13-59-109297, 8255caf, Windows USB 24/96) passed all 12 stages, 225 measured seconds. HID readback verified the original live settings after restoration. No measured stage reported clipping, transport errors, gaps over 2 ms or late DMA reloads. This checks digital processing and transport only.

| Stage | Core 1 mean | IRQ mean / peak (us) |
| --- | ---: | ---: |
| Direct | 10.0% | 51.6 / 57 |
| DSP baseline | 29.2% | 147.6 / 158 |
| Ten-band PEQ | 49.0% | 246.9 / 258 |
| Bass | 32.5% | 164.9 / 176 |
| Width | 29.8% | 151.5 / 162 |
| Crossfeed | 31.0% | 156.8 / 167 |
| Balance | 29.3% | 149.5 / 160 |
| Limiter | 32.3% | 163.6 / 174 |
| Full DSP | 56.3% | 283.7 / 297 |
| Gain sweep | 56.8% | 286.3 / 326 |
| Filter changes | 56.5% | 284.6 / 317 |
| EQ bypass switching | 47.1% | 237.7 / 371 |

Gain, filter and bypass stages recorded 1,925, 482 and 58 swaps. Two excluded setup windows entering DSP baseline and PEQ reached 427 us, leaving 73 us against the 500 us budget. The 485 us boot peak predates the stages. Profile those changes and the 96 us mean difference between Direct and DSP baseline before changing more algorithms. Baseline retains delay, sample conversion and DSP comparison. Individual stage costs are not necessarily additive.

#### Block processing candidates

Windows USB at 24-bit / 96 kHz. The original and C runs used Full (225 measured seconds), with Short (90 seconds) for A and B. Setup peaks cover the two excluded windows per stage. Each interrupt has a 500 us budget at 96 kHz.

| Build | Change | Hardware status |
| --- | --- | --- |
| A - 379dba1 | Skip settled identity bands and neutral spatial effects. Keep the limiter delay and detector running at unity gain. | Short PASS |
| B - c42daca | Build A plus block processing during preamp and EQ bypass ramps. Preserve the dry-frame filter reset. | Short PASS |
| C - 96132d3 | Build B plus batched PCM conversion, independent USB reference capture and simultaneous filter fades. | Full REVIEW three times |

| Run | Core 1 baseline | Core 1 ten-band PEQ | Core 1 full DSP | Measured IRQ peak | Setup IRQ peak |
| --- | ---: | ---: | ---: | ---: | ---: |
| 8255caf | 29.2% | 49.0% | 56.3% | 371 us | 427 us |
| A | 17.7% | 44.2% | 51.2% | 330 us | 412 us |
| B | 17.2% | 44.5% | 51.5% | 306 us | 413 us |
| C run 1 | 11.2% | 37.2% | 44.4% | 268 us | 254 us |
| C run 2 | 11.5% | 37.3% | 44.4% | 266 us | 257 us |
| C long track | 11.4% | 37.3% | 44.4% | 268 us | 262 us |

Each benchmark restored the original controls. The first two Full C runs (02-44-36-678910 and 02-49-54-512699) ended in REVIEW. In each run the host closed and reopened the 24/96 interface five times during filter edits, roughly 214 and 210 seconds into measurement respectively. The verification run changed from 4 to 5 and from 8 to 9. Both runs averaged 44.4% on Core 1 during full DSP and restored the original settings. The trigger is unconfirmed. The tool now flags restarts separately from silence.

The long-track repeat (02-57-07-642665) passed filter edits with 481 swaps. Balance and EQ bypass each saw two USB close/open pairs and a verification restart. These also require REVIEW. The last two interruptions were 131 seconds apart. A fixed five-minute periodic fault is unconfirmed. All 12 stages passed individually across C runs, but no single C run passed uninterrupted.

C showed no underruns, overruns, TX stalls, unexpected packets, late DMA reloads, reported USB gaps over 2 ms or PCM clamps in the measured stages. The largest interrupt including setup left 232 us. These counters do not cover time when the host closes the stream. Keep C on the development branch pending a continuous Full pass. Next isolate host stream changes using a single continuous 24/96 source, then check audible transitions separately.

All three passed the ten host suites and matched the 8255caf host trace across eight formats. From the repository root, run `python firmware/tests/compare_dsp.py` with Git history and a C11 compiler, or append `--cc zig cc`. The test compares 768,000 stereo frames of DMA words and 16,000 snapshots of PCM verification, clipping and limiter readings. It exercises Direct switching, simultaneous edits and partial transitions. This checks the host simulation only. Verify timing on RP2350 and audible continuity separately.

#### USB stream restart investigation, 2026-12-29

The Windows playback tool and DSP benchmark now flag USB control events separately from PCM verification restarts. Replaying the three Full C logs showed five close/reopen pairs at iteration 251, five at 565, and two each at 899 and 1030. Each affected interval had a PCM verification restart with no new audio errors or late DMA reloads. The host selected the same 24/96 format again. A one-second format snapshot alone missed these events. These logs cannot identify the requesting process or establish why Windows reconfigured the device.

#### Channel swap and A/B updater

The user confirmed channel swap working on hardware on 2026-12-28. Its incremental CPU cost has not been measured separately.

The [A/B updater prototype](AB-UPDATES.md) separates the installation UF2 from the application package. Host simulations cover slot selection, interrupted programming and package transfer. The user installed A via native HID and then reported browser installation of 67e4d1b in B. GET_INFO confirmed slot B and CRC 3A14E04C. Native automatic B to A succeeded on 2e334e1. Hardware rollback still needs a separate check. Keep the standalone build and ROM recovery available.

After the A/B hardware checks, revisit Windows stream restarts with Spotify in Windows shared mode at a fixed DAC format and WASAPI Exclusive off. Record USB interface changes separately from DSP load. Then revisit v1.2 release readiness, the native Android proof of concept and configurable Direct Mode.

#### Remote BOOTSEL and future firmware updates

Implemented on the remote BOOTSEL branch. The controller requests the ROM UF2 drive via [Raw HID](USB_HID_PROTOCOL.md#remote-bootsel) after confirmation. Copy the UF2 manually. PICOBOOT-only entry is available to programming tools. The user confirmed that the web controller successfully entered BOOTSEL on hardware with firmware `5745a49` (2026-12-28). This covers the normal drive mode. PICOBOOT-only entry, flashing and reconnection, and physical recovery remain separate checks.

Future discussion and implementation:

- Windows toolbox. Validate the board, image family and reserved preset region. Use PICOBOOT-only entry and [picotool](https://github.com/raspberrypi/picotool) to program and verify a selected UF2. Reconnect and verify the running Git revision. Support authorized build, flash and benchmark sessions with the amplifier muted.
- Native companion apps. Evaluate Android USB Host permission prompts after re-enumeration and direct PICOBOOT transfers without filesystem access. Discuss desktop packaging, update sources, image integrity, progress reporting and interrupted updates. Keep physical BOOTSEL recovery.
- The experimental A/B path now programs the inactive slot through a separate HID loader. The existing ROM BOOTSEL path still supports manual UF2 recovery.

#### Native Android control during exclusive playback

Keep the existing [64-byte Raw HID protocol](USB_HID_PROTOCOL.md) as the first choice for the Android and Windows companion apps. It already covers EQ, DSP, presets, telemetry, Direct Mode, swap and remote BOOTSEL. Reuse it for future Now Playing messages if testing confirms adequate responsiveness. Leave UAC2 playback, media keys and diagnostic logging on their existing interfaces.

The user adjusted EQ, filter and volume on a Snowsky Melody during exclusive Android playback. [FiiO documents desktop WebHID](https://www.fiio.com/newsinfo/895409.html) and [native Android control for Melody](https://www.fiio.com/newsinfo/1070239.html). The browser HID permission prompt establishes the desktop path only. The native app transport and simultaneous access on this DAC remain unverified.

**Prototype on the Vivo V25e with Funtouch OS 14**

1. Use the [Android USB Host API](https://developer.android.com/develop/connectivity/usb/host) to request permission and identify the vendor HID interface by its descriptors and endpoints. Claim only that interface. Use [UsbRequest](https://developer.android.com/reference/android/hardware/usb/UsbRequest) for interrupt OUT and IN. Leave the audio and consumer-control interfaces alone.
2. Play 24/96 in exclusive mode with HiBy and Mornye separately. Test opening each player before and after the controller. Read GET_INFO and GET_STATUS, apply a small EQ cut, read the band back and restore it. Record player version, USB format, exclusive indicator, audible interruptions and permission prompts. Check UART for interface restarts and audio errors.
3. Test live edits, preset recall, background telemetry, screen lock, switching players, unplug and reconnect. Check media buttons. Measure control latency before adding metadata traffic. A stable USB rate alone cannot establish bit accuracy.
4. Test updates separately with playback stopped, exclusive mode released and the amplifier muted. After entering PICOBOOT the app must rediscover the USB device and may need new permission. Recheck the running revision and saved presets after flashing.

**Alternatives for future discussion**

- [WebUSB](https://developer.chrome.com/docs/capabilities/build-for-webusb) could speak PICOBOOT after reboot. Android browser entry from the running DAC would need a supported trigger. Check actual Windows driver binding and Android prompts before promising one-click operation.
- An in-app updater could transport chunks over HID or a vendor interface. Investigate [RP2350 A/B boot support](https://www.raspberrypi.com/documentation/pico-sdk/runtime.html), validated images, first-boot confirmation, recovery after power loss and preset isolation before selecting a flash layout. No partition sizes have been committed. Keep physical ROM recovery available. SWD remains a separate development option.

#### Future Direct Mode options

Let users choose which processing stages remain active. Keep **Strict Direct** as the default with the current complete bypass and unchanged channel order. A proposed **Custom Direct** option could retain selected functions such as channel swap, balance or the limiter. Decide the exact list during design. Show active exceptions on the controller and OLED. Reserve the existing USB-to-DMA PCM equality verdict for Strict Direct. Test custom routing against its selected behavior. Warn before bypassing attenuation or limiting because output level can rise.

#### Firmware update warning

The web controller requires confirmation before entering BOOTSEL. Apply the same warning and confirmation to future flashing tools.

> **Stop all audio before updating.** Stop playback in every app, including games and browsers. Turn off WASAPI Exclusive on Windows or USB exclusive access in your Android player. Close any app still holding the DAC. Mute or disconnect your amplifier. Keep the USB cable connected until the update finishes.

Explain that playback can resume after reconnection. Ask the user to check volume before unmuting. Avoid relying on silence alone to detect whether a player has released the DAC.

## V1 checkpoint, 2026-12-24

Direct Mode and audio block safety are on **main**. The firmware, controller and launcher still use the Pico HPDP DAC name. The branding checklist below tracks the transition to Micin DAC.

| Area | Evidence | Remaining work |
| --- | --- | --- |
| Direct Mode | Complete for V1. Eight formats tested in software. Paired hardware test passed on Windows at 24-bit / 96 kHz. | Further Direct scans are optional. |
| USB playback | Windows covered all eight formats cleanly. Android covered all eight with three underruns around transitions. | Investigate Android rate changes separately from Direct verification. |
| Endurance | Android completed 30 minutes at 24/96. Two Windows runs ended on stream closures after 1,457 and 1,100 seconds with no new audio errors. | Windows endurance remains incomplete. Equivalent full-DSP load across runs is unconfirmed. |
| Controls | Volume and track keys worked on both platforms. Sleep and resume worked without manual recovery. | Screen lock was tested only in the final second of the Android run. Extended locked playback remains unverified. |
| Storage | Save during playback and power-cycle recall of preset, DSP and brightness passed by observation. | Log repeated writes at 96 kHz and check overwrite, rename and delete after reboot. |
| Analog playback | External amplifier listening check passed on 2026-12-27, including heavy bass boost. | Matched-level analog measurements remain optional. |

### V1 source release

The latest Windows 24/96 DSP run passed for 300 seconds with 5,950 settings updates and zero detected late reloads. Playback returned automatically after a hardware reset. See [test details](PROJECT_CONTEXT.md#rapid-peq-changes-at-96-khz).

The Android 24/96 UART retest passed for 30 seconds with zero audio errors, zero late reloads and a 388 microsecond peak IRQ duration. The phone was locked only at the end. The [screen-lock check](V1%20Test%20Checklist.txt) remains optional.

[v1.0.0](V1_RELEASE.md) ships source code and a [Windows builder](../README.md#windows-x64-toolbox-build). The final changes replace the OLED font, retain the selected USB audio format across suspend and retry interrupted controller preset reads. Hardware follow-up is listed in the [V1 checklist](V1%20Test%20Checklist.txt). Public UF2 distribution remains deferred.

### Direct Mode hardware verification

Implemented a volatile integer bypass with web and OLED controls. Host tests compared 2,304,000 stereo frames across the eight formats and detected injected errors on both channels. Simulated button and browser actions passed.

Windows Direct Mode quick check passed at 24-bit / 96 kHz (USB report 2026-12-23 02-41-02, firmware 01cbc71-dirty). Each of ten consecutive seconds added 96,000 verified stereo frames. All 960,000 frames were non-silent with zero mismatches on either channel. No new audio errors, CDC drops or USB gaps above 2 ms. Longest gap 1,057 us. This covers steady USB PCM through DMA memory only.

Windows DSP negative control succeeded (USB report 2026-12-23 02-59-50). With Direct off, user slot 1 and preamp at -3.5 dB, the comparator detected the expected PCM inequality after aligning 96 frames of lookahead. Of 960,048 stereo frames at 24-bit / 96 kHz, 959,997 left samples and 959,999 right samples differed. No new audio errors, log drops or USB gaps over 2 ms.

Paired Direct check passed (USB report 2026-12-23 03-00-24). Both runs logged firmware 01cbc71-dirty, DSP comparison enabled, preset ID 8, no pending or edited flags, and -3.5 dB configured preamp at 24-bit / 96 kHz. With Direct on, all 960,000 non-silent stereo frames matched the USB reference over 10 seconds. No audio events, log drops or USB gaps above 2 ms. Longest gap 1,055 us. This verifies steady USB-to-DMA equality for this format.

The user observed about 13% Core 0 load and 10% Core 1 load in Direct Mode on the controller. Earlier full-DSP playback at 96 kHz showed roughly 60% Core 1 load. These are spot readings from separate runs.

- The eight-format Direct hardware scan and Android Direct verification were skipped by agreement for V1. They remain available as optional regression tests. No hardware equality claim extends beyond the tested Windows 24/96 path.
- Listen at low volume for clicks when switching, verify restored settings and check that reboot returns to DSP. Compare Core 1 load and normal DSP timing at 96 kHz. The reference words cost 32 KiB of additional ring storage.
- Physical I2S and host mixer behavior are outside the software comparison.

### Deferred branding

Keep Pico HPDP DAC in firmware and tools until the branding change is approved. Red Panda Acoustics is the proposed manufacturer. **RP Acoustics Lab** is the companion app for the full product line. **Micin DAC** is the first product. Its name draws on Indonesian audio enthusiasts' comparison of DSP to seasoning.

| Identity | Agreed name |
| --- | --- |
| Short brand and USB manufacturer | RP Acoustics |
| Product and USB product string | Micin DAC |
| Model | HPDP-01 |
| DSP engine | Micin DSP |
| Tagline | Season Your Sound. |
| Informal Indonesian tagline | Tambahkan micin secukupnya. |
| Mascot | Sleepy red panda |

- [ ] Update USB manufacturer and product strings. Verify the displayed names and controller connection on Windows and Android.
- [ ] Show Micin DAC, HPDP-01 and RP Acoustics on the OLED startup screen.
- [ ] Brand the web controller as RP Acoustics Lab and show the connected product separately. Carry the app name into the V2 Windows and Android apps.
- [ ] Update the firmware filename, test launcher, README, screenshots and setup instructions together. Verify that the documented UF2 path matches the build output.

### Android test setup

- Use the generated WAV playlist in Mornye bit-perfect mode for [USB format coverage](../README.md#eight-format-playlist-check). A single 24/96 track on repeat is suitable for endurance if the player keeps the stream open.
- Check disconnect and reconnect separately over a direct data connection. Simultaneous charging and playback is unavailable on the current vivo setup and excluded from this test plan.

## V2 companion apps, OLED and DSP

- Integrate Now Playing into the Windows and Android companion apps. Send title, artist, playback state, elapsed time and duration over the existing 64-byte Raw HID EP2 pair shared with DSP control and telemetry. Keep media keys on EP5. No additional endpoint is planned.
- Update OLED progress locally on Core 0 between host updates. Restore the home screen when metadata expires. Test Android media access during Mornye bit-perfect playback.
- Once Now Playing and Direct Mode work, revisit the four-button layout and OLED menus. Make Direct Mode visible and distinguish it from EQ bypass. Keep volume and track controls accessible during playback. Make it easy to reach presets, PEQ and Lights, then return to the song. Check that incoming track changes never interrupt an edit and that navigation still works without a companion app.
### V2 proposal - two EQ modules sharing 16 bands

- Evaluate a flexible pool of 16 stereo bands in place of the proposed fixed 15-band EQ. Allow a single 16-band EQ or splits such as 8+8, 10+6 and 12+4. Keep V1 at ten bands.
- Use PEQ 1 for headphone correction and PEQ 2 for personal tuning. Give each module independent bypass and preset selection. Bypassing a module should retain its settings. Reallocating bands should be an explicit choice.
- Preserve existing ten-band presets as PEQ 1 with PEQ 2 off. The V1 slot has room for only 15 band records. Plan a versioned storage migration and controller support for the split before enabling saves.
- Benchmark all 16 bands with full DSP at 96 kHz, including rapid edits and independent bypass changes. Check peak IRQ time against the 500 us deadline, late reloads and output continuity. CPU estimates remain unverified.

## V2.1 proposal - editable DSP chain

Allow the two EQ modules to occupy separate positions. One example is crossfeed → PEQ 1 → stereo width → PEQ 2 → bass boost.

- Let users drag effects into a different order in the companion app, including stereo width before or after PEQ. Save the order and individual effect switches with each preset. Older presets should retain the original order.
- Keep the preamp first and limiter last by default. Preserve Strict Direct as a bypass of the entire chain. See [future Direct Mode options](#future-direct-mode-options).
- Have Core 0 validate the order and publish it to Core 1 at an audio block boundary. Test live changes for clicks, filter state transitions and 96 kHz timing. Use balance and crossfeed to verify order-dependent behavior. Identical left/right EQ and linear width can sound the same in either order.
- Consider parallel wet/dry mixing separately after measuring the CPU and memory budget. Keep routing changes out of the v1.2 performance comparison.

## Low-priority backlog

- Keep V1 on UAC2. Selectable UAC1 compatibility is outside the V1 and V2 plans. Revisit it if a specific playback device needs it. The DAC is playback-only and has no microphone input.

## Hardware check on 2026-12-20

- The user confirmed the OLED and host volume build worked on Windows after refreshing the WebHID page. Home screen controls and PEQ editing are documented in the [README](../README.md).
- Windows detected both HID interfaces and the CDC port. The compiled UF2 descriptor check confirmed EP2 IN/OUT for PEQ and EP5 IN for volume.
- Earlier idle logs showed about 0.55% Core 0 activity with no USB audio stream. Repeat with music playing, live PEQ edits and button input. Check for audio gaps, underruns, overruns and I2S stalls. The later hardware check confirmed Android host volume and track controls.

## PEQ and DSP work

- On 2026-12-21 the user still heard distortion with the revised limiter and 20 Ω IEMs connected to the line output.
- On 2026-12-27 the listener reported a substantial improvement in overall sound quality with an external headphone amplifier and no audible distortion even under extreme bass boost. This suggests the earlier direct load contributed. The amplifier was an Aeri Audio CMOY. Track and playback level were not recorded. A controlled comparison would use the same track and preset at matched listening levels, with USB and DMA counters recorded.

- The stereo-linked limiter runs after width and balance and before PCM24 conversion. The stream fade follows the delay. At 44.1, 48, 88.2 and 96 kHz the delay is 44, 48, 88 and 96 frames respectively, including in bypass. Two adjacent peak windows cover the delay. Peaks requiring the current gain reduction restart a 26 ms hold to prevent gain recovery between bass peaks. A linked gain ramp attacks within lookahead and returns toward unity with a 100 ms time constant. The final sample guard handles live re-enabling.
- The +10 dB host stress test in `firmware/tests/limiter.c` measures residual RMS relative to the fitted sine after one second of settling. At 48 kHz the 40 Hz result dropped from 2.08482% to 0.00004% with the release hold. These digital results exclude the DAC and connected load.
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

## Core ownership

- Core 0: TinyUSB device stack, USB HID/CDC control handling, buttons, OLED, and app-facing status requests.
- Core 1 handles DSP or integer bypass and prepares I2S buffers in the DMA interrupt. Its foreground loop writes queued flash snapshots.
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

- Stereo PCM16 and PCM24 support 44.1, 48, 88.2 and 96 kHz. The host chooses alternate 1 for packed PCM24, alternate 2 for PCM16 and alternate 0 for idle. EP1 OUT maxima are 582 and 388 bytes respectively. Both streaming settings use the same 4-byte feedback endpoint. PCM16 samples are scaled by 256 into signed PCM24 before the choice of float DSP or integer bypass. Both feed 32-bit I2S slots.
- Host conversion, display and DSP tests passed. For hardware validation, play each of the eight Windows formats at low volume through a line input. Switch bit depths at each rate and change rates at each depth. Check left/right order, level, EQ controls, volume keys and the USB input indicator. Use the root test launcher, option 2, to confirm pcm_bits and i2s_rate. Check for rising usb_unexpected_pkt_sizes, underruns, overruns or txstall during steady playback.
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

#### Android playback

The tester reported using Spotify and Mornye on a **vivo V25e running Funtouch OS 14**. The UART report records one continuous 300-second run at 24-bit/96 kHz on firmware `024185f-dirty` with the Warm preset and -4 dB preamp. It does not identify the active app or the original audio format. The measured format describes the USB stream reaching the DAC.

The run passed with zero new underruns, overruns, TX stalls, unexpected packets or UART drops. The longest USB gap was 1,031 microseconds. Feedback correction ranged from 103 to 123 ppm. The since-boot IRQ peak remained at 439 microseconds.

#### Android format sweep, 2026-12-22

The Mornye FLAC retest on the vivo V25e (UART report 22-46-27, firmware `024185f-dirty`) observed all eight USB formats in playlist order. Both PCM16 and packed PCM24 reached 44.1, 48, 88.2 and 96 kHz. Each had 35 consecutive clean seconds except 24/96, where the scan finished at the ten-second target. This measures negotiated USB formats only. The earlier Mornye WAV sweep stayed at PCM16.

The sweep failed on three underruns. At iterations 153 and 225 the counter rose in the same reporting interval as the 16/96 to 24/44.1 and 24/48 to 24/88.2 changes. At iteration 261 the stream returned to PREFILL just before 24/88.2 changed to 24/96. No overruns, I2S stalls, malformed packets, measured USB gaps over 2 ms, UART drops or missing reports. Investigate timing of the last packet, ring starvation and host interface closure before changing underrun classification.

#### Windows format sweep, 2026-12-22

The USB report at 23-00-23 on firmware `024185f-dirty` covered all eight formats but failed during steady 24-bit playback. Four reported packet lengths (76, 346, 340 and 388 bytes at iterations 246, 307, 317 and 347) were each 188 bytes below a plausible packet size. Two callback gaps exceeded 2 ms at 88.2 kHz (2.002 and 18.020 ms). There were no underruns, overruns or I2S stalls.

Windows showed a Generic USB Hub (05E3:0610) upstream after the failed run and a direct root hub connection after the repeat. These observations suggest the USB path may matter. They do not establish the cause.

The 23-10-41 repeat on the same reported firmware passed all eight Windows USB formats. Seven ran clean for 35 seconds each and 24-bit / 96 kHz reached 10 seconds. The longest reported callback gap was 1.108 ms. There were no unexpected packet sizes, underruns, overruns, I2S stalls, log drops or missing intervals. This checks USB format coverage only. Sample accuracy remains unverified and Android transition underruns remain open.

#### Windows 24-bit / 96 kHz stress run, 2026-12-22

USB report 23-30-34 on `024185f-dirty` ended INCOMPLETE at 1457/1800 seconds. No new audio errors, CDC drops or USB gaps over 2 ms. Longest gap 1088 us, since-boot IRQ peak unchanged at 466 us. The host repeatedly closed and reopened the stream roughly every 245-246 seconds. The final sample caught alt 0, PCM bits 0 and PREFILL. Earlier restarts fell between samples. Repeat with a single continuous track longer than 30 minutes to avoid player loop boundaries.

#### Android 24-bit / 96 kHz playback, 2026-12-23

UART report 00-07-07 on `024185f-dirty` passed 1800/1800 seconds. All stream closures preceded the first telemetry interval. No new underruns, overruns, I2S stalls, unexpected packets, UART drops or gaps over 2 ms. Longest gap 1048 us, maximum absolute feedback 124 ppm, since-boot IRQ peak unchanged at 340 us against a 500 us block budget.

User slot 1 (ID 8) remained selected with 0 dB preamp and no reported pending, error or edited flags. The earlier Windows run used ID 6 with edits and -7.6 dB preamp at the end. Full DSP settings are absent from UART telemetry, so this validates sustained playback without establishing equivalent DSP load or a successful save during playback.

#### User-reported hardware checks, 2026-12-22

- Windows and Android passed volume up/down and next/previous track controls.
- Sleep and resume worked without manual recovery. Android screen-locked playback was not separately confirmed.
- The DAC recovered from repeated intermittent connections with a loose OTG adapter. The user observed no corruption. This was an informal recovery check. No controlled direct-cable cycle count or flash integrity check was recorded.

## Preset implementation and validation

- The user reported channel balance working on hardware. Core 1 ramps the signed position over 128 frames after stereo processing and before linked limiting.
- Preset format v1 stores ten user slots with room for 15 band records per slot. The factory curves are compiled into the firmware. A 2816-byte bank contains one header page and ten slot pages. Core 0 rotates through 16 sectors starting at flash offset `0xFF0000`. Boot checks the format, CRC32 and field ranges and selects the latest valid generation. The previous sector stays intact during the next write.
- The live-save test build publishes a snapshot after one second without another queued change. Core 1 programs flash from SRAM with DMA interrupts enabled. Playback during writes has been observed on hardware. A logged run is still needed to quantify continuity. The home screen and controller distinguish pending writes from unsaved edits. LED and OLED levels are global. Screen sleep is temporary.
- Host tests exercised all slots, rotation, interrupted writes, corrupted data, boot recall, OLED navigation and simulated controller actions. For follow-up, log repeated 96 kHz preset changes and USB reconnection. Keep the physical flash test separate from simulated recovery tests.

- 2026-12-23 hardware feedback confirmed that saving during playback worked. The user noticed no interruption while using the web controller. No matching write log was available to verify audio continuity. The user confirmed that the saved preset, DSP settings and brightness survived a power cycle.

## V1.5 diagnostics plan

The diagnostics branch adds **Menu > Debug**. UP or DOWN selects USB COM or UART GP0. OK toggles the selected log. BACK exits. Disable both for Normal mode. Each change applies immediately and shares the one-second settings save delay with Lights. Wait for Settings saved before unplugging. Existing banks default to both on. The first reserved byte of the version 1 bank stores disabled outputs without changing the bank size.

Toolbox option **13** reads 30 load samples via HID and saves a report under `tools/Reports/HID`. Close other controllers. Run it once per log setting with the same audio format, DSP and COM port state. Compare reports with option 4. The load is rounded to whole percentages before sampling. Small differences can be measurement noise.

Normal mode skips log formatting and queuing. USB audio, media keys, HID telemetry, the COM interface, trial health checks and PCM counters remain active. A few bytes already in transport can drain after switching off. Enable the matching log before starting serial tests or the DSP benchmark.

- [x] Simulate OLED navigation, all four log combinations and persistent settings.
- [x] Both logs stayed off after a physical restart on 2e334e1. The user reported an open, silent COM14. HID confirmed mask 0 on slot A and Windows still listed COM14. An independent serial read was blocked by port access.
- [x] The user confirmed enabling USB logs resumed output in the existing COM14 terminal without a restart. A later HID read showed both logs off.
- [x] Android 24/96 telemetry regression on 2026-12-29 passed 30/30 s via ESP32-S3 on COM13. Build 2e334e1, high load dsp preset 8, Direct off. Mean Core 0/1 load 13.7%/45.2%, IRQ peak 237 us, longest USB gap 1018 us. Zero UART drops, audio errors, late DMA reloads or PCM clamps. All 2,879,952 checked frames were non-silent. The user confirmed playback continued with the phone locked. Local report `tools/Reports/UART/2026-12-29 19-08-10 - UART - PASS - Android V1 regression.txt`.
- [x] UART-only mode persisted after moving the DAC from the phone to Windows. HID mask 2 on 2e334e1. After clearing both buffers, COM13 received 5213 bytes (iterations 9 through 13) and COM14 received zero bytes in five seconds.
- [x] USB-only mode verified with both cables connected and HID mask 1. After clearing both buffers, COM14 received 5240 bytes (iterations 45 through 49) and COM13 received zero bytes in five seconds.
- [x] Compared 30 HID samples per mode at 24-bit/88.2 kHz on slot A, 2e334e1, preset 7. Both logs on and both off returned 12% Core 0, 29% Core 1, 160 us mean IRQ and zero clamps. Peak IRQ was 167 us on and 166 us off. Whole-percent readings cannot resolve small changes. The off run used the benchmark reply matcher after option 13 rejected unexpected HID acknowledgements twice.
- [x] Option 13 passed 30 samples on 2e334e1. In a separate two-reader hardware test, 60 queries succeeded with 59 unrelated replies ignored and zero retries.
- [x] 2026-12-29 at 24/96, preset 8 on 2e334e1, with COM14 open and draining. USB-only and both-on runs each collected 30 HID samples. Core 0 averaged 13.13% for each. Core 1 averaged 45.27% and 45.30% respectively. Mean IRQ was 228.4 us for each and peak IRQ was 237/238 us. Neither run showed clamps, retries or DSP changes. Local HID reports 19-19-31 and 19-26-52. The UART effect was below the resolution of this comparison.
- [x] Both outputs off at 24/96 on the same preset and build, 30 HID samples. COM14 stayed open and received zero bytes. Core 0 averaged 13.13%, Core 1 averaged 45.20%, IRQ mean 228.4 us and peak 234 us. No clamps, HID retries or DSP changes. Local HID report 19-30-53. All three logging configurations had the same mean Core 0 and IRQ readings. The 0.10 percentage point spread in Core 1 averages is too small to attribute to logging given rounded telemetry and one run per mode.
- [x] Controlled watchdog rollback on the project DAC. Slot B trial marker at 1.53 s, slot A restored and CRC verified at 9.58 s. See AB-UPDATES.md for coverage.
- [x] Windows Spotify shared-mode baseline at 24/88.2 on 2026-12-29. Firmware 2e334e1, preset 7, EQ and limiter enabled, USB logging on. All 300 intervals passed. The replay showed no USB interface transitions or PCM verification restarts. All 26,460,000 expected frames were checked, including 26,405,976 non-silent frames. Mean Core 0/1 load was 12%/29%, measured IRQ peak 169 us, longest USB gap 1063 us and no late reloads, audio errors or clips. Local report `tools/Reports/USB/2026-12-29 02-11-57 - USB - PASS - 24bit 88200Hz - 300s.txt`.
- [x] Spotify shared mode at 24/96 on 2026-12-29 passed 300/300 seconds with the same firmware and preset 7. No USB interface changes, PCM verification restarts, late reloads, audio errors, clips or gaps over 2 ms occurred during measurement. Longest gap 1359 us, mean Core 0/1 load 13.1%/31.4%, IRQ peak 167 us of 500 us. The earlier 88.2 kHz lines were queued before measurement. Local report `tools/Reports/USB/2026-12-29 02-21-16 - USB - PASS - 24bit 96000Hz - 300s.txt`.
- [x] Windows 24/96 endurance passed 1800/1800 seconds on 2026-12-29 with build 2e334e1 and user preset 8 (`high load dsp`). All ten EQ bands, -4 dB preamp, +6 dB bass, 30% crossfeed, 150% width, centered balance and limiter stayed active. No DSP swaps, USB interface changes, PCM restarts, gaps over 2 ms, audio errors, log drops, late DMA reloads or clamped channel samples. Core 0 averaged 13.3% (14% peak), Core 1 45.1% (46% peak). IRQ mean 227.8 us, measured peak 238 us, leaving 262 us of the 500 us budget. Longest USB gap 1379 us. The raw verification counter advanced by 172,799,952 frames, all non-silent. This measures stream continuity with processing enabled. Local report `tools/Reports/USB/2026-12-29 02-40-50 - USB - PASS - 24bit 96000Hz - 1800s.txt`.
- [x] Uninterrupted Full benchmark at 24/96 on 2026-12-29, firmware 2e334e1, Spotify shared mode. All 12 stages passed with zero USB interface changes, late DMA reloads or PCM clamps. The tool restored and verified the original settings. Full DSP averaged 13.2% on Core 0 and 45.1% on Core 1 with a 236 us IRQ peak. Gain sweep reached the run peak of 272 us, leaving 228 us (45.6%) of the 500 us budget. Gain, filter and bypass stages recorded 1939, 483 and 58 DSP swaps respectively. Local report `tools/Reports/Benchmarks/2026-12-29 02-29-14-091423 - DSP benchmark.txt`. The older restarts did not recur in this run. Their cause remains unconfirmed.
- During the 2026-12-28 session the user had a Roblox AI data center game running in the background and heard a continuous hum even with Spotify muted. The game's output device was unverified. For the next Windows shared-mode test, close Roblox and other audio sources, check per-app routing in Volume Mixer and run Spotify alone first. Compare with the game running separately if needed. The rollback result is independent of this listening observation.

### 1.5.0-rc1 preparation

- [x] Confirmed preset saves and recall across both slots with 2e334e1. See the [A/B test procedure](AB-UPDATES.md). Report saved locally as `tools/Reports/Presets/2026-12-29 19-44-38 - Preset round trip.txt`.
- [x] Browser update and remote BOOTSEL now block pending saves, storage errors and unsaved edits. Physical recovery remains available via BACK + RESET or BOOT + RESET.
- [x] Use one CMake version for OLED Info and program metadata.
- [ ] Test the candidate on A and B, including playback, Info version, preset retention and browser update guards. Keep the release source-only and the A/B updater experimental pending validation.
