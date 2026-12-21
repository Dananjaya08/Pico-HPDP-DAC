# Pico HPDP DAC

**High Performance Digital Processing**

A USB stereo DAC with a ten-band parametric equalizer, built around a **Waveshare RP2350-Plus 16 MB** and a **PCM5102A**. Tune a band from the OLED or drag its point in the browser. The RP2350 processes the audio, so you can close the controller and keep listening.

**Development build** · UAC2 · 16-bit and 24-bit stereo · 44.1, 48, 88.2 and 96 kHz · USB audio, control and logs over one cable

> [!WARNING]
> **Temporary USB IDs.** This firmware uses VID `0xCAFE` and PID `0xDACC` for development. Other devices may share these IDs, so the controller or log monitor could connect to the wrong device. Before distributing compiled firmware or shipping hardware, [replace both IDs with an authorized pair](#usb-identifiers-and-distribution).

[Wiring](#hardware-and-wiring) · [Build and flash](#build-and-flash) · [Windows controller](#using-the-control-app-on-windows) · [OLED controls](#oled-and-buttons) · [Roadmap](document/ROADMAP.md) | [GPLv3](#license)

![Pico DAC controller connected at 48 kHz with ten EQ nodes and a combined response curve](document/images/controller.png)

These screenshots show an earlier build labeled **Pico DAC** or **Pico DAC USB audio development**. The current firmware advertises **Pico HPDP DAC**.

The colored curves show individual filters. The red line includes enabled EQ bands, preamp and bass boost before limiting. This example shows the limiter bypassed. It starts **enabled** on reboot.

> [!IMPORTANT]
> **Use a line input or headphone amplifier.** The [PCM5102A datasheet](https://www.ti.com/lit/ds/symlink/pcm5102a.pdf) specifies a minimum load of 1 kΩ. Distortion was still audible with 20 Ω earphones connected directly during a high-gain test. The cause remains unresolved pending a test with a suitable load. The firmware also generates a startup test tone before the first USB stream. Start with the amplifier volume down.

Settings reset on reboot. Persistent presets are still on the roadmap. On the prototype, 24-bit playback passed a 30-second check at 88.2 kHz and a five-minute check at 96 kHz with no new underruns, overruns or I2S stalls. See [test results and limits](document/ROADMAP.md#hardware-playback-results).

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

## Build and flash

Set `PICO_SDK_PATH` to your Pico SDK 2.3.1 installation. Use an Arm Cortex-M33 toolchain, CMake, Ninja, picotool and pioasm. The repository includes TinyUSB.

```sh
cmake -S firmware -B firmware/build -G Ninja -DPICO_BOARD=waveshare_rp2350_plus_16mb -DPICO_PLATFORM=rp2350-arm-s -DPICO_COMPILER=pico_arm_cortex_m33_gcc
cmake --build firmware/build
```

Hold **BOOT** while connecting USB, then copy `firmware/build/pico_dac_stage3a.uf2` to the bootloader drive. The board restarts after the copy. Keep the amplifier turned down during startup.

## Using the control app on Windows

1. Plug in the DAC, select it as your sound output and start at low volume.
2. In the project folder run `py peq_controller.py` or `python peq_controller.py`. Leave the terminal open. Open [the controller](http://127.0.0.1:8765/peq_controller.html) in Chrome or Edge if needed.
3. After updating the firmware or app, press **Ctrl+F5**. Click **Connect HID**, select **Pico HPDP DAC**, and wait for the ten bands to load. The COM port is only for diagnostics.

<details>
<summary>Check the Windows playback format</summary>

Open **Settings → System → Sound**, select the **Pico HPDP DAC** output and check **Format**. This development build advertises 16-bit and 24-bit stereo at 44.1, 48, 88.2 and 96 kHz. 16-bit playback has been reported working on the board. The image below shows the earlier 24-bit build.

Start playback and check the OLED or **USB input** in the controller. These show the active USB stream format, which can differ from the source file when the host converts audio. If the host closes the stream, the controller shows Idle. Refresh with Ctrl+F5 after flashing.

![Windows Sound properties showing 24-bit 44.1 kHz and 48 kHz formats](document/images/windows-audio.png)

</details>

### Tune the sound

![Stereo width, headphone crossfeed and bass boost controls at their neutral values](document/images/dsp.png)

1. Play a stereo track. Set **Preamp** to -4 dB for a flat EQ width test. Move **Stereo width** to 115% and compare with **Reset width** at 100%. At 0% both channels play their average. A disabled slider after connecting means the firmware lacks width support.
2. Drag a numbered graph point horizontally for frequency and vertically for gain. Scroll over it for Q. The band cards allow precise values. Try **Peak** first. Low-pass and high-pass affect the entire track and can make it very quiet.
3. Watch the clipping warning and reduce preamp when boosting. The graph shows EQ, preamp and bass boost. The warning also accounts for the maximum extra gain from widening. It cannot detect actual clipped samples.
4. With headphones, set width to 100% and play a recording with a guitar or drums far to one side. Try **Headphone crossfeed** at 15%, then compare with **Crossfeed off**. The opposite ear should hear a little of the low frequencies. Centered vocals should stay centered. Width at 0% already gives mono.
5. To test **Bass boost**, start with a flat EQ, 100% width, crossfeed off and -6 dB preamp. Try +3 dB, then compare with **Bass off**. The red curve includes the 120 Hz shelf. A disabled control after connection means the firmware lacks support.
6. Move **Channel balance** toward the ear you want louder. At L 50% the left channel stays unchanged and the right channel plays at half amplitude (about -6 dB). At either end only one output plays. **Center balance** restores both. Balance follows width and crossfeed, stays active during EQ bypass and is applied before the limiter. The EQ graph shows the response before balance.
7. Changes apply live. **EQ enabled** and **Flat EQ** leave bass boost, preamp, width and crossfeed alone. Use **Bass off**, **0 dB**, **Reset width** and **Crossfeed off** to reset them separately. Disconnecting keeps settings until reboot. Crossfeed defaults to off and is disabled in the app on older firmware.

## OLED and buttons

| Home | PEQ editor |
| --- | --- |
| ![OLED streaming at 48 kHz with preamp at minus 8.8 dB](document/images/oled-home.jpg) | ![OLED editing a 24 Hz peaking filter with Q 1.00](document/images/oled-peq.jpg) |

| Button | Home | PEQ editor |
| --- | --- | --- |
| UP / DOWN | Send a host volume key | Adjust the highlighted value |
| OK | Tap for PEQ or hold for Lights | Select the next field |
| BACK | Toggle EQ bypass | Return home |

The host controls volume. The OLED shows the requested direction, and **USB BUSY** means the key could not be sent. The editor skips gain for filters without a gain setting. After **PRE**, press OK to open **Channel balance**. DOWN moves left and UP moves right in 1% steps. OK cycles back to band selection. BACK goes home. The connected app picks up changes on its next status poll.

### Light controls

Hold OK for 0.8 seconds on the home screen to open **Lights**. UP and DOWN select a row, OK changes it, and BACK returns home.

- **Board LED** cycles through Dim (2% PWM, default), Off, Full and Medium (20%). The GP25 indicator keeps its heartbeat when enabled.
- **OLED level** cycles through Normal (default), Medium, Dim and Night.
- **Screen off** blanks the display. Press any button to wake it. The first press only wakes the screen.

To darken both lights, switch the LED off first, then select Screen off. Settings reset on reboot. Separate power lights on modules are unaffected.

<img src="document/images/oled-lights.jpg" width="420" alt="Lights menu with board LED, OLED level and screen off options">

## Playback level

The fixed -20 dB cut has been removed. Lower the host or amplifier volume before first playback. The stereo preamp starts at 0 dB after each reboot. Adjust it from -24 to +12 dB in 0.1 dB steps using the WebHID slider or press OK until PRE is selected and use UP/DOWN. Set -20 dB for the previous playback level.

Core 1 ramps gain over 128 streamed frames before the filters. EQ bypass and Flat EQ preserve the preamp. The 0 dB button resets it. The graph estimates clipping risk from the combined response. Full-scale peaks can clip with positive gain. The stereo-linked sample-peak limiter starts enabled after reboot.

## Testing the limiter

Flash the updated UF2 and press **Ctrl+F5** before connecting. Start at low playback volume. With the limiter on, try a bass-heavy track and raise bass boost in small steps. The gain reduction meter shows the largest attenuation in each 200 ms window. A quiet track can read 0 dB. Lower preamp gain if the meter stays high. Return boosts to zero and lower volume before comparing bypass. The graph shows the response before limiting.

Both channels share the same attenuation. The ceiling is -1 dBFS with about 1 ms lookahead, a 26 ms hold before a 100 ms release time constant and no makeup gain. Bypass keeps the same delay. PEQ bypass leaves the limiter active. This limits digital sample peaks. Intersample peaks and clipping already present in the source can still occur.

## Diagnostics and development

![Controller telemetry with Core 0 at 7%, Core 1 at 28% and estimated chip temperature at 23.4 degrees Celsius](document/images/telemetry.png)

These values are a snapshot. Core 0 handles USB, the screen, buttons and filter preparation. Core 1 handles audio DMA and DSP. The chip temperature is an uncalibrated estimate.

### Windows playback check

Install Python and run `python -m pip install pyserial` once. Double-click [DAC Logs.cmd](DAC%20Logs.cmd). The launcher and monitor are in this one file. Close other serial monitors first.

1. Select a Windows audio format, enable the DSP settings you want to test and play music continuously. Leave the format fixed during a run.
2. Press Enter for five minutes, 2 for 30 seconds or 3 for 30 minutes. The timer starts when the DAC reports an active stream. A host can stream silence, so confirm you hear music.
3. Read the summary or share the last four lines of the timestamped text file in `DAC Reports`. Each file includes the raw log. Ctrl+C ends a test early.

**PASS** means no new monitored errors during that interval. **FAIL** flags new underruns, overruns, TX stalls or malformed packets. **REVIEW** flags USB gaps over 2 ms, dropped log data or a new IRQ peak reaching the DMA block budget. **INCOMPLETE** means the continuous test could not finish. The IRQ peak is cumulative since boot. Listening quality and DSP settings are outside the scope of this check.

Option 4 follows raw logs and reconnects after flashing. GP0 and GP1 are free because UART logging is disabled.

- [Hardware and project context](document/PROJECT_CONTEXT.md)
- [PEQ math and hardware checks](document/PEQ_REVIEW.md)
- [USB HID protocol and controller tests](document/USB_HID_PROTOCOL.md)
- [Roadmap and remaining validation](document/ROADMAP.md)

## USB identifiers and distribution

**Development only.** This prototype uses VID `0xCAFE` and PID `0xDACC`. These values are temporary. Other devices may use the same pair, which can make the controller or log monitor select the wrong device. Do not distribute a production build using this pair.

Before publishing a UF2 for general use or shipping hardware, obtain a VID/PID pair you are authorized to use. Update [the firmware IDs](firmware/src/usb_ids.h), [the WebHID filter](peq_controller.html), [the COM monitor](DAC%20Logs.cmd) and [the packet test](document/USB_HID_PROTOCOL.md) together. Rebuild and test audio, PEQ, volume keys and logging after Windows detects the new identifiers.

## License

The original Pico HPDP DAC firmware, controller, utilities and tests are licensed under the [GNU General Public License, version 3 only](LICENSE) (`GPL-3.0-only`). This software comes without warranty.

Third-party components retain their own licenses and notices. See [third-party components and references](document/THIRD_PARTY.md) for details.

## Git workflow

- `main` contains the integrated development build. The original UAC2 baseline is commit `d1a84ae`.
- Start new feature branches from `main`.
- Keep generated build output and the old copied project out of this repository.
