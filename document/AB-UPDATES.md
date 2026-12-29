# A/B firmware updater

Experimental branch for the Waveshare RP2350-Plus 16 MB only. The standalone build still works independently. The new loader replaces that firmware during the first install. No audio is available until an application has booted successfully. The old standalone image does not automatically become slot A.

## Before you start

- Export any important presets and keep a working standalone UF2 outside the AB folder. The previous remote BOOTSEL build is a suitable fallback.
- Connect only one DAC. Use a reliable USB data connection. Stop all audio, disable WASAPI or USB exclusive access, close monitors and other controllers, and mute or disconnect the amplifier. Keep it muted through all resets.
- Use trusted local builds. CRC32 detects accidental damage. Anyone with access to the updater HID interface can install an unsigned application. This prototype has no signing, hardware write protection or production USB identifiers. Do not distribute it as a commercial updater.

Native HID queries filter replies by protocol, operation and sequence with a fixed deadline. Only read-only status, band, preset name and identity queries retry once after timeout. Writes, resets and flash operations never retry. The native installer uses a process lock. Browser installs use a same-origin Web Lock. These locks do not coordinate across browsers, profiles or native and web tools. Always close other clients before updating.

## Finding the loader on Windows

The empty loader exposes only Raw HID (CAFE:DACD). Audio, COM and EQ control return after an application boots. Refresh the updater and click **Check connection** for a read-only identity check. The EQ picker redirects a selected loader to the updater.

If Chrome shows an empty list, close both pickers and open **00 - START HERE - DAC Tests.cmd**. Choose **12** for native HID installation. Option 12 automatically requests loader entry from a confirmed A/B app after confirmation. Save or discard edits first. The tool also accepts an already running loader. For manual recovery hold BACK, tap RESET and release BACK. Select the trusted application number and type **INSTALL** only after following the precautions above. Enter cancels at confirmation. Keep USB connected until the tool verifies the running slot and image CRC. If confirmation fails, check the running build before retrying.

With one DAC connected, run `python tools/Tests/ab_install.py --install <package.bin>` or use option 12. The tool checks the inactive slot, then verifies the active slot and CRC after reboot. Starting from a running app also compares the active preset ID, its ten bands and DSP settings and all preset names. Inactive preset contents, temporary channel swap and Direct mode are outside this check.

For a read-only check run `python tools/Tests/ab_install.py`. The tool uses hidapi from the benchmark dependencies or the Python environment.

## First install

1. Toolbox option **11** builds two files under `tools/Firmware/AB`. Option **9** is the original standalone firmware. Installing a standalone UF2 replaces the A/B loader.
2. Enter physical BOOTSEL or use the existing controller's **Enter BOOTSEL** command on a standalone build. Copy `Install-loader-<revision>.uf2` to the RP2350 drive. This is the only UF2 for A/B setup. The board should now appear as **Pico HPDP DAC Updater**.
3. Open toolbox option **1** in Chrome or Edge, hard refresh and expand **Firmware update**. Open the A/B updater. Leave the local server running. Select `Application-<revision>.bin`. Use the packaged file under AB, never the raw CMake binary. Confirm the audio precautions and select the updater.
4. Wait for upload, readback, a silent trial boot and a second restart. If the browser has no permission for the newly connected application, use **Verify running build** to select the DAC. Check the slot and build. Reconnect the controller and check the OLED Git revision, preset names and volume before unmuting.

## Subsequent updates

Use the same updater and select the new application package. Choose the DAC. The app requests the updater over Raw HID after checking for pending preset writes. Grant the browser permission for the updater if requested. Transfer, slot selection, CRC checks, flash readback and restart are automatic. The browser may require another device selection when the USB identity changes. No drive access is needed for these updates.

## Recovery

- Before the first successful trial, failure returns to the HID updater. Send a known-good package.
- A failed trial with a valid previous image falls back on reset or watchdog expiry. If the app boots but sounds wrong after confirmation, reinstall a known-good package. The startup test cannot detect every DSP fault.
- Hold **BACK** (GP13) while tapping **RESET** to force the updater. Release BACK before starting an upload. With no working app or updater, hold **BOOT**, tap RESET, then release BOOT. Copy the known-good standalone UF2 to the ROM drive. Reinstalling the loader later can rediscover old slots.
- If the browser loses a reply, check the running build or reconnect to the updater. Never deliberately unplug during erase or programming.

## Flash and boot contract

All addresses are offsets into 16 MiB flash. The loader is linked at offset zero. The application is a normal secure Arm image built with the SDK copy-to-RAM layout. The loader uses [rom_chain_image](https://www.raspberrypi.com/documentation/pico-sdk/runtime.html) to map one 256 KiB launch window. The application restores the last QMI aperture for preset reads.

| Region | Offset | Size |
| --- | --- | --- |
| Slot A journal | 0x0ff000 | 4 KiB |
| Slot A image | 0x100000 | 256 KiB |
| Slot B journal | 0x2ff000 | 4 KiB |
| Slot B image | 0x300000 | 256 KiB |
| Reserved E10 workaround sector | 0xfef000 | 4 KiB |
| Existing preset ring | 0xff0000 | 64 KiB |

The receiver stages the package in SRAM. Only after validating its size and CRC does it erase the inactive journal, then erase, program and compare each image sector. It writes the manifest last. The host never chooses an address. Boot scans both images and chooses the latest valid confirmed generation. An untried newer candidate gets one attempt. Separate journal pages record manifest, trial spent and confirmation, each with the same checked record.

Before launching the candidate the loader records the attempt and starts an eight-second watchdog. The silent trial requires USB configuration and two consecutive approximately one-second windows with 800 to 2200 DMA blocks and no late reloads. It disables UI edits and preset saves. On success the app requests a reset with the slot and manifest CRC in watchdog scratch. The single-core loader rechecks the image and writes confirmation. On failure the previous confirmed image stays eligible. This is startup recovery with a custom journal, independent of the ROM's partition-table A/B scheme.

## Controlled rollback test

Use a spare board with an already confirmed application when possible. This replaces the inactive slot, including any older fallback in it. Save edits and back up presets. Follow the muting and playback precautions above. Have the working application and physical BOOTSEL recovery available.

1. Build with `python tools/Tests/build_ab.py --rollback-test`. The isolated build folder contains a .rollback package. Standard builds omit the test code. The regular installers reject the test marker.
2. Run `python tools/Tests/rollback_trial.py` and confirm only after checking the displayed slots. The silent trial sends a dedicated HID marker instead of confirming. Allow the watchdog to expire without pressing buttons or disconnecting USB.
3. The test requires the marker, return of the original slot and CRC, and a matching preset snapshot. A missing marker requires review even if the board recovered. The next successful normal update overwrites the spent trial. This procedure does not test a power interruption.

## Evidence and remaining hardware tests

Run `node tools/Tests/test_ab_update.js <package.bin>` and compile `firmware/tests/ab_slots.c` with a C11 compiler, then pass the same package to the executable. They simulate WebHID transfers and flash faults. They do not exercise the RP2350 ROM, USB enumeration or real watchdog.

- [x] Native HID installation confirmed. The running app reported slot A with CRC `BDD2A0F8`, matching build `89609f3`. Chrome initially listed no loader.
- [x] On 2026-12-28 the automatic native installer switched B (67e4d1b, CRC 3A14E04C) to A (2e334e1, CRC 5C09FD1F) with no physical loader entry. GET_INFO verified the target CRC and slot. All 18 names, active preset 7, its ten band records and DSP settings matched. COM14 resumed reports.
- [x] Recalled the inactive custom preset ID 8 (high load dsp) after each update. Its DSP settings and ten bands matched the original. Other inactive slots were checked by name only.
- [x] User confirmed browser update A to B on 67e4d1b. Native GET_INFO subsequently confirmed B and its CRC.

For a browser retest, use **Check connection** on the updater to record the running slot and CRC. Upload a different application package through the browser. Verify B, compare its CRC with the selected package and check **Menu > Info** for the Git revision and slot. Repeat for A. Earlier builds including `89609f3` display only the revision. A successful swap alone does not test failure recovery.
- [x] On 2026-12-29, holding BACK while tapping RESET entered the HID updater. Its HPDPAB01 reply identified confirmed slot A.
- [x] Holding BOOT while tapping RESET exposed the RP2350 drive. INFO_UF2.TXT reported UF2 Bootloader v1.1 and picotool confirmed 16 MB flash. Normal operation resumed on slot A (2e334e1, CRC 5C09FD1F). This checked ROM access and return to the application without rewriting firmware.
- [x] 2026-12-28 controlled hardware rollback using d0692de. Slot B trial C2B6FD4C sent its marker at 1.53 s after the install acknowledgement. Original slot A (2e334e1, 5C09FD1F) verified at 9.58 s, including matching 18 preset names, active ID 7, active DSP and ten bands. The next normal update replaced this spent trial. Physical power interruption remains untested.
- [x] On 2026-12-29 build 2e334e1 passed A to B to A. Temporary ID 17 saved different preamp values on A and B and survived each reboot. Acoustic (ID 6), its full settings and all 18 names matched after cleanup. ID 17 was empty again and both logs stayed off.
- [ ] Verify playback on both slots with the release candidate before merging.

### Repeat the preset test on a development board

This writes both application slots and replaces the previous fallback image. Use one DAC with the exact running package. Stop audio, disable exclusive access, mute the amp, close controllers and monitors, save edits, and turn off Direct and channel swap. Check the preset IDs first. In this example 17 is empty and 8 is the saved reference.

```powershell
python tools/Tests/preset_roundtrip.py tools/Firmware/AB/Application-2e334e1.bin --empty 17 --reference 8
```

Type TEST only after checking the preflight. Keep USB connected through both installations. The script checks the temporary name and contents before deleting it. If interrupted, inspect the newest report in `tools/Reports/Presets`, verify the running slot and compare the probe name and settings before manual cleanup. This checks same-version persistence. Cross-version migration and physical power loss need separate tests.
