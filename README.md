# Pico HPDP DAC

**High Performance Digital Processing**

**[Start here](00%20-%20START%20HERE%20-%20DAC%20Tests.cmd)** on Windows. Double-click the numbered launcher in the project root. Choose **9** to [build your own UF2](#windows-x64-toolbox-build), **2** for Windows tests, **3** for Android or **7** for the [V1 checklist](document/V1%20Test%20Checklist.txt).

A USB stereo DAC with a ten-band parametric equalizer, built around a **Waveshare RP2350-Plus 16 MB** and a **PCM5102A**. Tune a band from the OLED or drag its point in the browser. The RP2350 processes the audio, so you can close the controller and keep listening.

**v1.5.0-rc1 source prerelease** | [Release notes](document/V1_5_RC1.md) | [OLED menu](#oled-and-buttons) | [Experimental A/B updater](document/AB-UPDATES.md)

**[v1.0.0 source release](document/V1_RELEASE.md)** · UAC2 · 16-bit and 24-bit stereo · 44.1, 48, 88.2 and 96 kHz · USB audio, control and logs over one cable

> [!WARNING]
> **Temporary USB IDs.** This firmware uses VID `0xCAFE` and PID `0xDACC` for development. Other devices may share these IDs, so the controller or log monitor could connect to the wrong device. Before distributing compiled firmware or shipping hardware, [replace both IDs with an authorized pair](#usb-identifiers-and-distribution).

[Wiring](#hardware-and-wiring) · [Build and flash](#build-and-flash) · [Windows controller](#using-the-control-app-on-windows) · [OLED controls](#oled-and-buttons) · [Roadmap](document/ROADMAP.md) | [GPLv3](#license)

![Pico HPDP DAC web controller at 24-bit / 96 kHz with a stored preset, DSP controls and the response graph](document/images/controller-overview.png)

The **high load dsp** preset shown here is a stress-test example. For a neutral starting point, load the **Flat** factory preset.

The colored curves show individual filters. The red line includes enabled EQ bands, preamp and bass boost before limiting. The stereo limiter is enabled in this example. Factory presets start with the limiter **enabled**. User slots remember the limiter setting.

> [!IMPORTANT]
> **Use a line input or headphone amplifier.** The [PCM5102A datasheet](https://www.ti.com/lit/ds/symlink/pcm5102a.pdf) specifies a minimum load of 1 kΩ. Distortion was still audible with 20 Ω earphones connected directly during a high-gain test. With an external headphone amplifier, the listener reported clean playback even with extreme bass boost. The firmware also generates a startup test tone before the first USB stream. Start with the amplifier volume down.

The prototype recalled its saved [preset](#preset-library) and brightness settings after a power cycle. The prototype passed five-minute 24-bit/96 kHz USB playback checks on Windows and a vivo V25e running Funtouch OS 14. Windows also passed a 30-second 24-bit/88.2 kHz check. See [test results and limits](document/ROADMAP.md#hardware-playback-results).

## System overview

[Full system map](document/images/micin-system-map.png) | [Printable PDF](document/images/micin-system-map.pdf) | [Interactive map](document/images/micin-system-map.html) (download and open locally)

Core 0 receives USB audio and handles controls. Core 1 reads the shared ring buffer and prepares 48-frame blocks for DMA. Direct Mode skips the DSP chain while keeping transition fades.

![Audio signal flow with separate EQ bypass and Direct Mode routes](document/images/micin-signal-flow.png)

**V1 hardware tests before the final fixes.** Windows 24/96 passed a five-minute DSP stress test and resumed playback automatically after one hardware reset. Host tests exercised all eight formats. On Windows at 24-bit / 96 kHz, the comparison detected changes with DSP active and matched all 960,000 stereo frames with Direct on. The check covers steady USB PCM through DMA memory. The other Direct hardware formats and Android Direct checks are optional and unverified. See [validation results and open issues](document/ROADMAP.md).

## Hardware and wiring

The diagram shows the **3.3 V VIN version** of the GY-PCM5102 module. Check the supply marking on your own module before wiring VIN. Use the GPIO labels below, since the diagram groups signals by function.

![RP2350 connected to the PCM5102A, four-pin I2C OLED and four active-low buttons](document/images/wiring.png)

| Part | Connections |
| --- | --- |
| PCM5102A audio | BCK → GP2, LCK/LRCK → GP3, DIN → GP4 |
| PCM5102A configuration | SCK and FMT → GND, XSMT → 3.3 V, GND → common ground |
| 128 × 64 SSD1306/SSD1315 OLED | SDA → GP6, SCL → GP7, VCC → 3.3 V, GND → common ground |
| Four buttons | UP → GP10, DOWN → GP11, OK → GP12, BACK → GP13. Connect the other side of each switch to GND. Internal pull-ups are enabled. |
| Status LED | Onboard GP25. No external LED required. |

<details>
<summary>See the breadboard prototype</summary>

<img src="document/images/prototype.jpg" width="520" alt="Waveshare RP2350-Plus, PCM5102A and OLED button module running on a breadboard">

</details>

## Windows toolbox

Install Python 3.12 or newer, then double-click [00 - START HERE - DAC Tests.cmd](00%20-%20START%20HERE%20-%20DAC%20Tests.cmd) in the project root. The only extra package needed for the serial tools is pySerial.

| Option | Action |
| --- | --- |
| 1 | WebHID controller in your browser |
| 2 | USB playback checks and raw logs |
| 3 | Android playback checks through a USB-UART adapter |
| 4 | Saved logs in `tools/Reports` |
| 5 | Flashable builds in `tools/Firmware` |
| 6 | Generate or open the stereo WAV test pack in `tools/Test Audio` |
| 7 | V1 testing checklist |
| 8 | Most recently modified report |
| 9 | [Build the firmware](#build-and-flash) and open the UF2 folder on success |
| 10 | [Run the DSP benchmark](#automatic-dsp-benchmark-on-windows) with USB logging enabled |
| 11 | Build the experimental A/B loader and application for the 16 MB board |
| 12 | Install an A/B application over HID and verify the running slot and CRC |
| 13 | Sample CPU load and IRQ timing over HID even when both logs are off |

Options **12** and **13** use Python `hidapi`. Install it with `python -m pip install hidapi` if missing. Option **13** saves 30 readings under `tools/Reports/HID`. Close the controller and keep playback and DSP settings fixed during the sample.

### Where files live

- `tools/Firmware` contains one shared Windows and Android image after building. `tools/Test Audio` holds generated WAVs.
- `tools/Reports/USB` and `tools/Reports/UART` separate the two logging paths. Completed reports include the date, result, and format or scan type in their names.
- `tools/Controller` holds the WebHID app. `tools/Tests` contains the [firmware builder](tools/Tests/build_firmware.py), test runner and audio generator.
- `firmware/src` and `firmware/tests` contain firmware code and host tests. `firmware/build` contains local build products.
- `document` contains the roadmap, checklist, protocol and references. `document/history` holds early evaluations.
- `archive` is local only. It holds the original projects, reference screenshots and camera files.

## Experimental A/B updater

For the 16 MB Waveshare board, toolbox option **11** builds a dedicated loader UF2 and a separate application package. The first install replaces the standalone firmware. Read [installation, recovery and test status](document/AB-UPDATES.md) before flashing. Keep a standalone UF2 for recovery.

**Already using A/B?** Use **11** to build and **12** to install the new `Application-*.bin`. Flashing the standalone UF2 from option **9** replaces the loader. Before installing, save edits, stop audio, disable exclusive playback, close other controllers and mute or disconnect the amp. Keep USB connected until verification finishes. Check **Menu > Info** for the Git revision and active slot.

## Build and flash

### Windows x64 toolbox build

1. Install Python 3.12 or newer and enable **Add Python to PATH**. Download the [v1.0.0 source ZIP](https://github.com/Dananjaya08/Pico-HPDP-DAC/archive/refs/tags/v1.0.0.zip) and extract the whole folder to a short, writable path such as `C:\HPDP`. A Git checkout also works.
2. Double-click **00 - START HERE - DAC Tests.cmd** and select **9**. The builder reuses matching packages in your Pico SDK installation under your Windows profile. Missing packages download from Raspberry Pi, xPack, Kitware and Ninja (up to 395 MB). It checks their SHA-256 hashes before extraction and caches them under `%LOCALAPPDATA%\HPDP\tools`.
3. Wait for **BUILD OK**. The firmware folder opens with **Pico HPDP DAC.uf2**. Use this development image for local tests only. Flash manually using the steps below.

You can build offline once all six packages are available. Building needs neither a connected DAC nor pySerial. To build from a terminal, run `python tools/Tests/build_firmware.py` from the project root.

**If a build fails**, keep the old UF2 separate from the new test results. The builder replaces the output only after checking the RP2350 UF2 layout. For download or checksum errors, reconnect to the internet and retry option **9**. For compiler errors, check `firmware/build/toolbox/build.log`.

### Manual build

Set `PICO_SDK_PATH` to your Pico SDK 2.3.1 installation. Use an Arm Cortex-M33 toolchain, CMake, Ninja, picotool and pioasm. The repository includes TinyUSB.

```sh
cmake -S firmware -B firmware/build -G Ninja -DPICO_BOARD=waveshare_rp2350_plus_16mb -DPICO_PLATFORM=rp2350-arm-s -DPICO_COMPILER=pico_arm_cortex_m33_gcc
cmake --build firmware/build
```

### Flash the board

Hold **BOOT** while connecting USB, then copy `tools/Firmware/Pico HPDP DAC.uf2` to the bootloader drive. The board restarts after the copy. Keep the amplifier turned down during startup.

### Remote BOOTSEL on Windows

Install a firmware build with remote BOOTSEL support once using the physical BOOT button. For subsequent updates, the controller can restart the board into its built-in bootloader. The user still copies the UF2.

1. Save your edits and wait for any preset write to finish. Stop all audio. Disable WASAPI Exclusive or USB exclusive access and close any app holding the DAC. Mute or disconnect the amplifier.
2. Refresh the controller with **Ctrl+F5**, connect HID and expand **Firmware update**. Choose **Enter BOOTSEL** and confirm. The button stays disabled on older firmware.
3. Audio, HID and COM disconnect. Look for **RP2350** in File Explorer. Copy the compatible UF2 to that drive and keep USB connected until the board reboots. To test without flashing, press RESET once the drive appears.
4. Reconnect HID and check the revision under **Info** on the OLED. Check playback volume before unmuting.

If the controller cannot connect, use the physical BOOT procedure above. A program with access to the vendor HID interface can also request BOOTSEL. Only grant access to trusted clients.

## Using the control app on Windows

1. Plug in the DAC, select it as your sound output and start at low volume.
2. Double-click **00 - START HERE - DAC Tests.cmd**, choose **1** and leave the controller server window open. Open [the controller](http://127.0.0.1:8765/peq_controller.html) in Chrome or Edge if needed.
3. After updating the firmware or app, press **Ctrl+F5**. Click **Connect HID**, select **Pico HPDP DAC**, and wait for the ten bands to load. The COM port is only for diagnostics.

<details>
<summary>Check the Windows playback format</summary>

Open **Settings → System → Sound**, select the **Pico HPDP DAC** output and check **Format**. The firmware advertises 16-bit and 24-bit stereo at 44.1, 48, 88.2 and 96 kHz. 16-bit playback has been reported working on the board. The image below shows the earlier 24-bit build.

Start playback and check the OLED or **USB input** in the controller. These show the active USB stream format, which can differ from the source file when the host converts audio. If the host closes the stream, the controller shows Idle. Refresh with Ctrl+F5 after flashing.

![Windows Sound properties showing 24-bit 44.1 kHz and 48 kHz formats](document/images/windows-audio.png)

</details>

### Tune the sound

![Lower half of the web controller showing all ten EQ bands with filter type, gain, frequency and Q controls](document/images/controller-bands.png)

1. Play a stereo track. Set **Preamp** to -4 dB for a flat EQ width test. Move **Stereo width** to 115% and compare with **Reset width** at 100%. At 0% both channels play their average. A disabled slider after connecting means the firmware lacks width support.
2. Drag a numbered graph point horizontally for frequency and vertically for gain. Scroll over it for Q. The band cards allow precise values. Try **Peak** first. Low-pass and high-pass affect the entire track and can make it very quiet.
3. Watch the clipping warning and reduce preamp when boosting. The graph shows EQ, preamp and bass boost. The warning also accounts for the maximum extra gain from widening. It cannot detect actual clipped samples.
4. With headphones, set width to 100% and play a recording with a guitar or drums far to one side. Try **Headphone crossfeed** at 15%, then compare with **Crossfeed off**. The opposite ear should hear a little of the low frequencies. Centered vocals should stay centered. Width at 0% already gives mono.
5. To test **Bass boost**, start with a flat EQ, 100% width, crossfeed off and -6 dB preamp. Try +3 dB, then compare with **Bass off**. The red curve includes the 120 Hz shelf. A disabled control after connection means the firmware lacks support.
6. **Swap L/R** exchanges channels before DSP. Swap resets on reboot and stays unchanged when you load a preset. Move **Channel balance** toward the ear you want louder. At L 50% the left channel stays unchanged and the right channel plays at half amplitude (about -6 dB). At either end only one output plays. **Center balance** restores both. Balance follows width and crossfeed, stays active during EQ bypass and is applied before the limiter. The EQ graph shows the response before balance.
7. Changes apply live. **EQ enabled** and **Flat EQ** leave bass boost, preamp, width and crossfeed alone. Use **Bass off**, **0 dB**, **Reset width** and **Crossfeed off** to reset them separately. Disconnecting keeps settings until reboot. Crossfeed defaults to off and is disabled in the app on older firmware.

### Direct Mode (No MSG added)

**Lower the host volume before switching either way.** Direct Mode skips channel swap, the preamp, all ten EQ bands, bass, crossfeed, width, balance and limiter. EQ bypass alone skips only the ten bands. Both routes keep transition fades. Host volume and any processing on the computer or phone still apply.

- Web controller: refresh with Ctrl+F5, connect, select **Direct Mode** and confirm. The graph and controls preview DSP settings while Direct is on. Changes take effect when you return to DSP.
- On the OLED, press OK, select **Direct mode**, lower host volume and press OK to confirm. BACK cancels. Repeat to restore DSP.
- The selected preset and DSP settings survive switching. Direct Mode itself is temporary and starts off on every boot.

[Audio signal flow with both bypass paths](document/images/micin-signal-flow.svg)

## Preset library

This build adds eight protected starting points (Flat, Bass Boost, Vocal, Treble Boost, V-Shape, Warm, Acoustic and Gaming) plus **ten separate user slots**. The curves are starting points for listening. The factory Flat preset resets all sound controls, while **Flat EQ** in the editor only resets the bands.

1. Connect the matching WebHID controller. Choose a preset and click **Load**. Selecting a row alone leaves the current sound unchanged.
2. Adjust the sound. An asterisk marks unsaved edits. Choose a **User** slot, enter a name of 1 to 16 printable ASCII characters and click **Save**. Confirm before replacing an occupied slot.
3. **Wait for Stored before unplugging.** The live-save test firmware queues a write one second after the last save or settings change, even during playback. Wait for the OLED dots to clear. An error means the current settings may only be in RAM. Saving during playback and restoring settings after a power cycle worked in hardware testing. Repeated writes under load still need a logged check.
4. Restart the DAC. It should recall the last stored selection, including the ten bands, EQ bypass, preamp, width, crossfeed, bass, balance and limiter. Unsaved edits do not survive reboot. Keep the amplifier low when recalling a louder preset.

**Rename** preserves the stored sound. **Delete** on the active slot restores factory Flat. **Export live** downloads the current sound including edits as JSON. **Import JSON** applies a file to the live controls. Save to a user slot to keep it. If an import is interrupted, reload a known preset before listening.

On the OLED, press OK and choose **Presets**. UP and DOWN cycle through **LOAD** entries and then **SAVE** destinations. Empty slots appear only under SAVE. OK selects or confirms, BACK cancels. New slots get a Custom number and can be renamed in the app. The home screen shows the active name, `*` for edited sound, `...` for pending storage and `ERR` for storage errors.

The firmware reserves the final 64 KiB of the 16 MiB flash for preset storage. Do not use this region for other data. Back up important presets before changing firmware or erasing the board.

## OLED and buttons

| Home | PEQ editor |
| --- | --- |
| ![OLED streaming at 48 kHz with preamp at minus 8.8 dB](document/images/oled-home.jpg) | ![OLED editing a 24 Hz peaking filter with Q 1.00](document/images/oled-peq.jpg) |

**v1.1.0** adds a menu with Presets, Equalizer, Direct mode, Tracks, Lights and Info. The photos above show the earlier layout. On v1.0.0, hold BACK for presets and Direct, hold OK for Lights and hold UP or DOWN to change tracks.

| Button | Home | Menu | Equalizer |
| --- | --- | --- | --- |
| UP / DOWN | Tap for volume, hold for next / previous | Move selection | Adjust value |
| OK | Open menu | Open selection | Next field |
| BACK | Toggle PEQ bypass | Return home | Return to menu |

**Check your firmware** with OK, UP, OK from home. The menu starts at Presets and wraps up to **Info**. It shows the firmware version, Git revision and UTC configuration time. A dirty suffix indicates local changes at configuration. A source archive without Git metadata shows unknown. Older builds log their revision as `fw=` in the live serial log.

At home, release UP or DOWN before 0.8 seconds for one volume step. Hold UP for next or DOWN for previous. Each hold skips once without changing volume. In **Tracks**, a short press skips immediately. BACK returns to the menu. The first press when the screen is off only wakes it. The host player decides how to handle previous, including whether to restart the current track. The OLED shows the requested action. **USB BUSY** means the key could not be sent. No controller app is required. The editor skips gain for filters without a gain setting. After **PRE**, press OK to open **Channel balance**. DOWN moves left and UP moves right in 1% steps. Press OK again for **Input channels**. UP swaps left and right, DOWN restores normal routing. OK cycles back to band selection. BACK returns to the menu. The connected app picks up changes on its next status poll.

### Debug controls on the v1.5 development branch

Open **Menu > Debug**. UP or DOWN selects USB COM or UART GP0. OK toggles that output immediately. Both default to on. Turning both off selects Normal mode. Wait for **Settings saved** before disconnecting power. BACK returns to the menu.

COM stays visible even when USB logging is off. Re-enable USB logging for options **2** and **10**, or GP0 logging for option **3**. Audio and HID controls stay available in either mode. See the [diagnostics checklist](document/ROADMAP.md#v15-diagnostics-plan) for measured results and open tests.

### Light controls

Press OK from home and choose **Lights**. UP and DOWN select a row, OK changes it, and BACK returns to the menu.

- **Board LED** cycles through Dim (2% PWM, default), Off, Full and Medium (20%). The GP25 indicator keeps its heartbeat when enabled.
- **OLED level** cycles through Normal (default), Medium, Dim and Night.
- **Screen off** blanks the display. Press any button to wake it. The first press only wakes the screen.

To darken both lights, switch the LED off first, then select Screen off. LED and OLED brightness use the same idle write delay as presets. The display wakes on reboot. Separate power lights on modules are unaffected.

<img src="document/images/oled-lights.jpg" width="420" alt="Lights menu with board LED, OLED level and screen off options">

## Playback level

The fixed -20 dB cut has been removed. Lower the host or amplifier volume before first playback. The Flat preset starts at 0 dB. Other presets can restore a different preamp level. Adjust it from -24 to +12 dB in 0.1 dB steps using the WebHID slider or press OK until PRE is selected and use UP/DOWN. Set -20 dB for the previous playback level.

Core 1 ramps gain over 128 streamed frames before the filters. EQ bypass and Flat EQ preserve the preamp. The 0 dB button resets it. The graph estimates clipping risk from the combined response. Full-scale peaks can clip with positive gain. Check the saved limiter setting before playback.

## Testing the limiter

Flash the updated UF2 and press **Ctrl+F5** before connecting. Start at low playback volume. With the limiter on, try a bass-heavy track and raise bass boost in small steps. The gain reduction meter shows the largest attenuation in each 200 ms window. A quiet track can read 0 dB. Lower preamp gain if the meter stays high. Return boosts to zero and lower volume before comparing bypass. The graph shows the response before limiting.

**PCM CLIP** flashes for two seconds when the connected controller observes new 24-bit clamps after the limiter and before the stream fade. Lower the preamp or enable the limiter. Direct Mode skips this conversion. The indicator requires v1.1.0 with clip telemetry. Source clipping, intersample peaks and analog overload are outside its scope.

Both channels share the same attenuation. The ceiling is -1 dBFS with about 1 ms lookahead, a 26 ms hold before a 100 ms release time constant and no makeup gain. Bypass keeps the same delay. PEQ bypass leaves the limiter active. This limits digital sample peaks. Intersample peaks and clipping already present in the source can still occur.

## Diagnostics and development

The [controller overview](document/images/controller-overview.png) shows the USB input depth, both cores' workload and the temperature estimate just above the graph.

The readings refresh every 2.5 seconds. Core 0 handles USB, the screen, buttons and filter preparation. Core 1 handles audio DMA and DSP. The chip temperature is an uncalibrated estimate.

### Windows playback check

Install Python and run `python -m pip install pyserial` once. Double-click [00 - START HERE - DAC Tests.cmd](00%20-%20START%20HERE%20-%20DAC%20Tests.cmd) and choose **2**. Close other serial monitors first.

1. Select a Windows audio format, enable the DSP settings you want to test and play music continuously. Leave the format fixed during a run.
2. Press Enter for five minutes, 2 for 30 seconds or 3 for 30 minutes. The timer starts when the DAC reports an active stream. A host can stream silence, so confirm you hear music.
3. Read the summary or share the last four lines of the timestamped text file in `tools/Reports`. Each file includes the raw log. Ctrl+C ends a test early.

### Automatic DSP benchmark on Windows

Open the root launcher and select **10**. The local web app owns the HID and COM connections in one Python process. It binds to a random loopback port. For a fresh checkout install the two Python dependencies once from the project root using the same Python as the launcher.

```powershell
python -m pip install --only-binary=:all: --target tools/Tests/.deps hidapi==0.16.0 pyserial==3.5
```

1. Use a single Pico HPDP DAC with performance telemetry (f852694 or newer, including 8255caf). Disconnect the PEQ controller and close other serial monitors. Wait for preset operations to finish.
2. **Mute or disconnect the amplifier.** The test enters Direct Mode at source volume and changes filters automatically. Keep output muted through restoration. Play a continuous non-silent track at 24-bit/96 kHz on repeat. The app does not change Windows audio settings or start a player.
3. Choose Quick (about two minutes) or Full (just over four). Confirm mute and press Start. Avoid using the buttons or another controller. The first two reports after setup allow the chain to settle and establish a baseline.
4. Review the table or open `tools/Reports/Benchmarks`. Delta compares mean IRQ time with DSP baseline, in microseconds per 48-frame block. Repeat with the same track to compare builds. The limiter test measures enabled processing and does not guarantee gain reduction. DSP baseline bypasses EQ and limiter but retains their normal pipeline delay and diagnostics.
5. Stop restores settings and keeps the page available. **Exit tool** stops the run, attempts restoration, releases both device handles and ends the launcher and server. Closing only the browser tab leaves the server running. Use the printed address to reopen it or Ctrl+C in its console. Separate controller sessions and your browser are independent.

The tool snapshots live controls at HID precision, including fractional band centers and unsaved edits. It never sends save, load, rename or delete commands. If restoration fails or power is interrupted, keep the amplifier muted and use **Restore backup** with the same DAC. Boards share the development serial number. The recovery file is `tools/Reports/Benchmarks/pending-restore.json` and blocks new runs until resolved. Verify the original settings before listening.

The stages cover Direct, DSP baseline, ten-band PEQ, bass, width, crossfeed, balance, limiter, full DSP, a gain sweep, filter changes and EQ bypass. The benchmark uses a temporary -12 dB DSP preamp and a fixed test curve. Each stage uses the playback checks below. Additional REVIEW flags cover clipping, insufficient or unexpected updates and silence. Direct sample mismatches fail the test. Raw logs include setup transitions. Timing at stage boundaries is approximate.

### Playback test results

**PASS** means no new monitored errors during that interval. **FAIL** flags new underruns, overruns, TX stalls or malformed packets. **REVIEW** flags USB gaps over 2 ms, dropped log data or a new IRQ peak reaching the DMA block budget. **INCOMPLETE** means the continuous test could not finish. The boot IRQ peak is cumulative. Listening quality needs a separate check.

Fixed-format checks also flag USB audio interface changes, accepted rate requests, mount or power events and PCM verification restarts for **REVIEW**. A close and reopen can occur between two identical format readings. The report lists the events in order and gives the board uptime at the end of the reporting interval. A verification restart alone does not establish a USB restart. Keep the raw log to distinguish the two.

On builds reporting `perf=1`, USB and UART fixed-format tests use the same one-second load and temperature snapshots as HID. Leave the controller connected for live edits. No extra HID client is required. The first row sets a baseline. Each following row covers approximately one second. The report shows average and peak load readings, estimated chip temperature, mean and peak audio IRQ duration, remaining block time, PCM24 clamps and DSP update counts. The mean IRQ weights each block equally. Peak CPU is the highest one-second load reading. Missing timing windows or a measured IRQ reaching the budget trigger REVIEW. Clamps are diagnostic and do not change the transport verdict.

For a 30-second comparison, keep the saved preset and track fixed at 24/96. Leave sliders alone for 15 seconds, then drag one gain slider for 15 seconds. Compare the **No swaps** and **With swaps** lines. Any DSP update counts as a swap. Settings are snapshots of requested values and can miss changes between reports. Older firmware still supports the original transport checks.

Within a playback check, option 4 follows raw logs and reconnects after flashing. The same firmware mirrors logs to GP0 at 115200 8N1. GP1 stays free. No adapter is needed for USB playback.

### Direct Mode verification

Flash the unified UF2. For Windows choose **2** in the launcher. For Android choose **3** and select your UART adapter. Choose one of these tests.

- **6** compares USB PCM with DMA words for ten seconds in the current mode. Play one non-silent stereo track at a fixed format. With Direct off, set the preamp to -6 dB and let the change settle first. Expect **FAIL | DSP PCM equality** with differences in both channels. This is the intended negative control. Review transport errors separately. A neutral DSP chain can match after delay alignment.
- Lower host volume, switch Direct on and repeat **6** without changing the track or preamp. Expect **PASS | Direct Mode PCM equality** and zero differences. The launcher never changes device settings. Restore your original preamp manually afterward.
- **7** checks the eight-format playlist described below. Enable Direct before starting the playlist. Each format needs ten clean seconds with changing verification counters and non-silent input. Use exclusive playback or a player that follows file formats.
- The same quick test accepts the command-line flag <code>--direct</code>, optionally with <code>--uart COM13</code>. Reports go to the usual USB or UART folder.

Core 0 takes independent left and right references from received USB bytes. Core 1 aligns the DSP reference by 44, 48, 88 or 96 frames to account for lookahead, even with limiting disabled. Direct uses zero delay. It compares every complete steady-state block against the actual right-first, left-justified DMA words after publishing the buffer to DMA. A detected late reload invalidates the comparison run. Differences fail PCM equality. DSP counts cover the test window and Direct counts cover the whole uninterrupted run. Fades and partial blocks are excluded. This cannot establish source-file accuracy, capture the physical I2S pins, or measure analog quality.

### Eight-format playlist check

1. In **00 - START HERE - DAC Tests.cmd**, choose **6**. Copy the entire **Formats** folder to the phone. The eight 36-second stereo PCM WAV files cover 16 and 24 bits at 44.1, 48, 88.2 and 96 kHz. Each starts with two seconds left only and two seconds right only, then plays music. Use the Flat preset at low volume for the channel check.
2. Follow the UART instructions below. Select **3**, enter the adapter port and choose **5**. In Mornye enable bit-perfect mode, disable shuffle, repeat and crossfade, then play **All formats.m3u8** or queue the eight numbered WAVs in order. On Windows use **2**, then **5**, with a player that switches the USB format per track.
3. The logger records formats reported by the DAC. It looks for ten consecutive seconds per format with the expected payload rate (within 2%), continuous reports, no new audio errors and no USB gaps over 2 ms. It stops after covering all eight, five minutes from first playback, ten seconds idle or Ctrl+C. Check the saved report in option **4**. Unverified formats may have been converted upstream. This check cannot prove bit accuracy or identify the source file.

For the separate 30-minute Android endurance check, select **3**, enter the port and choose **3**. Repeat one 24/96 song or **Repeat - 24bit - 96000Hz.wav** continuously. If the player closes the stream between repeats, use a longer recording. For deliberate USB reconnect tests use raw logs separately, a known-good data cable and a direct connection.

### Quick recovery checks

- Windows menu **2 > 8** follows a board reset across USB reconnection. Wait for the prompt before pressing RESET.
- Android menu **3 > adapter port > 8** runs a 30-second 24/96 DSP check. Start playback with Direct off and lock the phone when prompted. Confirm audible playback separately.

### Android playback diagnostics

Use the same UF2 as Windows. Connect GP0 (UART0 TX) to the 3.3 V USB-UART adapter RX and GND to GND. Leave GP1, adapter TX and adapter power disconnected. Connect the adapter to the PC and the DAC USB port to the Android host. Open **00 - START HERE - DAC Tests.cmd**, choose **3**, enter the adapter COM port, then select a timed test or **4** for raw logs. Open the monitor before connecting the phone to capture USB enumeration. A serial terminal at 115200 8N1 with no flow control also works.

USB audio, HID and CDC stay enabled. With no CDC reader, `cdc_tx_queue_drops` can rise. UART tests check the independent `uart_tx_drops` counter instead. Preset IDs start at zero. The preset flag bits are described in the [HID protocol](document/USB_HID_PROTOCOL.md).

- [Hardware and project context](document/PROJECT_CONTEXT.md)
- [PEQ math and hardware checks](document/PEQ_REVIEW.md)
- [USB HID protocol and controller tests](document/USB_HID_PROTOCOL.md)
- [Roadmap and remaining validation](document/ROADMAP.md)

## USB identifiers and distribution

**Development only.** This prototype uses VID `0xCAFE` and PID `0xDACC`. These values are temporary. Other devices may use the same pair, which can make the controller or log monitor select the wrong device. Do not distribute a production build using this pair.

Before publishing a UF2 for general use or shipping hardware, obtain a VID/PID pair you are authorized to use. Update [the firmware IDs](firmware/src/usb_ids.h), [the WebHID filter](tools/Controller/peq_controller.html), [the COM monitor](tools/Tests/dac_tools.py) and [the packet test](document/USB_HID_PROTOCOL.md) together. Rebuild and test audio, PEQ, volume keys and logging after Windows detects the new identifiers.

## License

The original Pico HPDP DAC firmware, controller, utilities and tests are licensed under the [GNU General Public License, version 3 only](LICENSE) (`GPL-3.0-only`). This software comes without warranty.

Third-party components retain their own licenses and notices. See [third-party components and references](document/THIRD_PARTY.md) for details.

## Git workflow

- `main` contains the integrated development build. The original UAC2 baseline is commit `d1a84ae`.
- Start new feature branches from `main`.
- Keep generated build output and the old copied project out of this repository.
