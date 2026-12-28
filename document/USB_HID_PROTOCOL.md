# Pico HPDP DAC PEQ Raw HID protocol

The firmware exposes a vendor-defined HID interface with one 64-byte interrupt OUT report and one 64-byte interrupt IN report. The report interval is 1 ms. HID is interface 4, with OUT endpoint `0x02` and IN endpoint `0x82`. UAC2 remains on its existing endpoints; CDC debug endpoints are moved to avoid the HID endpoint pair. Both log outputs default on. Menu > Debug toggles USB CDC-ACM and GP0 UART0 TX at 115200 8N1 independently. GET_INFO byte 34 is 1 when routing is supported. Byte 35 bit 0 enables USB logs and bit 1 enables GP0 logs. Zero means Normal mode. The COM interface stays enumerated. SDK UART stdio stays disabled.

Reports have no HID report ID. Send a 64-byte packet with WebHID report ID `0`. Unused bytes must be zero.

## Direct Mode

GET_INFO byte 23 is 1 when supported. Byte 24 and GET_STATUS byte 20 report the mode. Bit 0 is the requested route and bit 1 is the route selected by the DMA handler. Values are 0 for DSP, 1 for entering Direct, 2 for leaving Direct and 3 for Direct. Mode selection can precede completion of the fade-in.

SET_SWAP (0x0E) takes 0 for normal or 1 for exchanged inputs in byte 3. Reply byte 4 echoes the requested routing. GET_INFO byte 25 indicates support and byte 26 reports the setting. GET_STATUS byte 42 mirrors it. Older firmware returns zero for the capability. Use this setting independently of presets. It resets on boot. Core 1 ramps over 128 DSP frames before the preamp. EQ bypass preserves routing. Direct Mode skips routing.

SET_DIRECT (0x0D) takes 0 or 1 in byte 3. Reply byte 4 gives the current mode flags. Poll GET_STATUS for completion. Warn about volume before requesting a change. The mode is independent of all saved settings and starts off at boot.

## Remote BOOTSEL

GET_INFO byte 27 equals 1 for remote BOOTSEL v1. Older firmware returns zero. Use the existing 64-byte Raw HID channel. Save edits, stop playback, release exclusive audio access, mute the amplifier and ask for confirmation before sending.

| Request byte | Value |
| --- | --- |
| 0 to 2 | Version 1, opcode `0x20`, sequence |
| 3 | 0 enables the UF2 drive and PICOBOOT. 1 selects PICOBOOT only for a compatible programming tool. |
| 4 to 10 | ASCII `BOOTSEL` |
| 11 to 63 | All zero |

The reply uses opcode `0xA0`. Byte 3 is 0 on acceptance, 1 on malformed input or 2 if busy (including pending preset writes). Byte 4 echoes the accepted mode. A valid request takes effect only after the matching IN transfer completes within 750 ms. On completion, Core 1 fades active output over up to one 48-frame block and feeds silence. Core 0 waits 100 ms before requesting ROM BOOTSEL. The USB device disconnects. Check the actual new device before attempting an update. The reply does not verify flash contents.

The marker protects against accidental commands only. Any client with Raw HID access can request a reboot. The web controller always requests mode 0. Physical BOOT plus RESET still provides recovery.

## Experimental A/B updates

Only slot applications advertise GET_INFO byte 28 equal to 1. Byte 29 is the confirmed slot (0 or 1), bytes 30 to 33 are the running payload CRC32, little-endian. The A/B controller sends opcode 0x20, mode 2 and ASCII `DACUPDATE` at byte 4, zero padded. This mode requests the custom loader after the acknowledgement and fade. The two existing ROM modes retain their meanings.

The loader uses a separate local HID identity CAFE:DACD with usage page FF00, 64-byte reports and no report ID. Requests contain AB hex, command, sequence, data length, uint32 LE byte offset, then up to 56 bytes of data. Replies echo bytes 0 to 2, followed by status (zero for success) and total bytes received at offset 4.

1. Identify returns ASCII HPDPAB01 at offset 8 and confirmed slot at 16 (2 means none).
2. Begin takes a 32-byte header at byte 8. Format is HPDPAB01, uint32 LE payload size, uint32 LE payload CRC32, 12-byte zero-padded revision, then uint32 LE CRC32 of the first 28 bytes.
3. Write accepts only the next contiguous offset. The entire payload is staged in SRAM.
4. Finish requires the exact final offset and no data. It verifies the payload, installs to the inactive slot and reboots for trial.
5. Restart without upload requires an existing confirmed slot and no data.

See [A/B update instructions](AB-UPDATES.md) for trust assumptions, recovery and pending board tests.

## Command packets

| Byte(s) | Meaning |
| --- | --- |
| 0 | Protocol version: `1` |
| 1 | Opcode: `0x01` GET_INFO, `0x02` GET_BAND, `0x03` SET_BAND, `0x04` SET_ENABLED, `0x05` GET_STATUS, `0x06` SET_PREAMP, `0x07` SET_WIDTH, `0x08` SET_CROSSFEED, `0x09` SET_BASS, `0x0A` SET_LIMITER, `0x0B` GET_LIMITER, `0x0C` SET_BALANCE, `0x0D` SET_DIRECT, `0x0E` SET_SWAP, `0x10` to `0x14` presets, `0x20` ENTER_BOOTSEL |
| 2 | Host sequence number, echoed in reply |
| 3 onward | Command-specific fields below |

GET_BAND puts the zero-based band index in byte 3. SET_ENABLED puts 0 or 1 in byte 3. SET_BAND uses byte 3 for band index, bytes 4–7 for unsigned little-endian frequency in Hz, bytes 8–9 for signed little-endian gain in centi-dB, bytes 10–11 for unsigned little-endian Q in milli-units, byte 12 for enabled (0 or 1), and byte 13 for filter type (`0` peaking, `1` low shelf, `2` high shelf, `3` low pass, `4` high pass, `5` band pass, `6` all pass). Existing band-enable and global-EQ-enable fields provide bypass, so command opcodes and packet layout stay unchanged. All types accept Q from 0.3 to 10. Older controllers used shelf slope S. Use the matching app. Frequency is 20 to 21608 Hz. Gain affects PK, LS and HS only.

### Preset extension

GET_INFO byte 22 reports 18 slots or zero on legacy firmware. GET_STATUS bytes 17, 18 and 19 report active slot, flags and an 8-bit library revision. Flag bits 0, 1 and 2 mean pending flash write, storage error and unsaved live edits. A successful command acknowledges an in-memory change. Wait for pending and error to clear before power loss.

| Opcode | Request and response |
| --- | --- |
| 0x10 GET_PRESET | Byte 3 selects slot 0 to 17. Reply bytes 4 to 7 give active slot, flags, revision and factory count. Bytes 8 to 23 contain a zero-padded ASCII name. Empty means unused. |
| 0x11 LOAD | Byte 3 chooses a nonempty slot. Replaces live edits. |
| 0x12 SAVE | Byte 3 chooses user slot 8 to 17. Bytes 4 to 19 hold a printable ASCII name, 1 to 16 characters, no leading space. Zero-pad all remaining bytes. Captures live controls and selects this slot. |
| 0x13 RENAME | Same name and slot layout as SAVE. Changes only the stored name. |
| 0x14 DELETE | Byte 3 selects an occupied user slot. Deleting the active slot recalls Flat. |

Clients confirm destructive actions before sending. GET_BAND additionally returns frequency in hundredths of a hertz at bytes 15 to 18 (uint32 LE). For SET_BAND, byte 14 equal to 1 selects this extended field. Keep the original whole-Hz field for older versions.

### DSP controls

SET_PREAMP takes a signed little-endian int16 in bytes 3–4, in tenths of a dB (-240 to +120). GET_INFO byte 9 signals support with 1. GET_INFO bytes 10–11 and GET_STATUS bytes 12–13 report the requested gain in the same units. A successful SET returns status 0. Older builds leave byte 9 zero.

SET_WIDTH takes an unsigned integer percentage at byte 3 (0 to 150). Values above 150 return status 1 without changing the target. GET_INFO byte 12 is 1 when supported and byte 13 reports the requested percentage. Older firmware returns zero for the capability flag. The controller disables width in that case. The 64-byte transport and existing fields are unchanged.

SET_CROSSFEED takes a whole percentage in byte 3. Zero disables it. Values above 30 return status 1 and preserve the current setting. GET_INFO byte 14 reports the maximum (30, or zero on older firmware) and byte 15 reports the requested percentage. Use the same 64-byte reports on EP2.

SET_BASS uses byte 3 for unsigned half-dB steps from 0 (off) to 12 (+6 dB). Invalid values return status 1 without changing the target. GET_INFO bytes 16 and 17 contain the maximum and requested step count respectively. A zero maximum means unsupported.

SET_BALANCE takes an unsigned position in byte 3. The range is 0 (left only) through 100 (center) to 200 (right only). Larger values return status 1 without changing the target. GET_INFO byte 20 is 1 when supported, and byte 21 reports the requested position. GET_STATUS byte 16 mirrors the position for OLED edits. Ignore both positions if the capability flag is zero. The opposite channel amplitude decreases linearly with distance from center over 100 steps.

GET_INFO bytes 18 and 19 indicate limiter support and requested enable state. Older firmware leaves byte 18 zero. SET_LIMITER accepts byte 3 equal to 0 (bypass) or 1 (on). Other values return status 1. GET_LIMITER returns the requested switch in byte 4 and peak gain reduction as an unsigned little-endian hundredths of a dB in bytes 5–6. A read starts a new peak window at the DMA block boundary. The visible app polls every 200 ms independently of device telemetry. The meter is shared across readers.

From v1.1.0, GET_LIMITER byte 7 equals 1 when bytes 8 through 11 contain the little-endian uint32 count of channel samples clamped to PCM24 since boot (wraps modulo 2^32). Core 1 publishes the previous block total at the next block boundary. Byte 12 carries Direct status. Direct bypasses conversion. Treat the first reading as a baseline and ignore these fields when byte 7 is zero.

GET_STATUS byte 14 reports active USB sample depth (16 or 24) or zero when idle. Byte 15 is 1 when this field is supported. Older firmware returns zero in byte 15, and the controller displays --. The host selects bit depth through UAC2 AudioStreaming alternate settings, independently of HID commands.

## Reply packets

| Byte(s) | Meaning |
| --- | --- |
| 0 | Protocol version `1` |
| 1 | Request opcode with bit 7 set |
| 2 | Echoed sequence number |
| 3 | Status: `0` success, nonzero invalid/unsupported command |

GET_INFO returns EQ enabled at byte 4 and sample rate (uint32 little-endian) at bytes 5–8. GET_BAND returns band index at byte 4, frequency uint32 Hz at bytes 5–8, signed gain int16 centi-dB at bytes 9–10, Q uint16 milli-units at bytes 11–12, enabled at byte 13, and filter type at byte 14. GET_STATUS returns estimated Core 0 time outside interrupt sleep as a percentage at byte 4, Core 1 DSP/audio work percentage at byte 5, and signed chip temperature in centi-degrees Celsius at bytes 6–7. GET_STATUS bytes 8 through 11 contain applied rate in Hz (uint32 little endian). SET replies acknowledge acceptance. GET_BAND reads the control copy.

### Performance telemetry in v1.2.0-dev

GET_STATUS byte 21 equals 1 when the following unsigned little-endian fields are present. Earlier firmware returns zero. The report remains 64 bytes.

| Bytes | Measurement |
| --- | --- |
| 22-25 | Peak audio DMA handler duration in microseconds for the most recently completed window |
| 26-29 | Sum of measured handler durations in microseconds for that window |
| 30-33 | Number of IRQs in the window. Zero means unavailable |
| 34-37 | PCM24 clamped channel samples since boot |
| 38-41 | DSP configuration swaps since boot |

The firmware samples load and temperature at the one-second log cadence. Reading GET_STATUS does not reset counters. The last two counters wrap at 32 bits. The tester uses the USB CDC or UART mirror to avoid competing with WebHID. The serial `perf=1` line also reports configured EQ enable, enabled band count, bass in half-dB steps, crossfeed and width percentages, balance (100 centered) and limiter enable. Direct Mode bypasses those settings. The timing measurement ends before the IRQ statistics bookkeeping.

## Host media keys and controller selection

If the first GET_INFO fails with `NotAllowedError: Failed to write the report` after an upgrade, press **Ctrl+F5** in the controller tab and reconnect. This resolved the reported Windows failure. Both HID interfaces share the same VID/PID and product name. An older controller can select the input-only interface. The original log did not identify the selected interface.

Host media keys use a separate Consumer Control interface (interface 5, EP5 IN, 2 bytes every 4 ms when queued). A short home-screen tap sends E9 00 for up or EA 00 for down on button release. At 800 ms a hold instead sends B5 00 for next track or B6 00 for previous track once. Each submitted key is followed by 00 00 when EP5 is ready. EP2 remains available for DSP and telemetry. The controller filters for vendor usage page 0xFF00 to select the original PEQ interface.

On hardware, start with the host volume low. Tap DOWN and UP on the home screen and verify a single step per tap. Hold UP and DOWN individually for two seconds each and verify one track action per hold with no volume step. Check that the wake press and menu navigation send no media keys. Verify simultaneous WebHID edits, CDC logging and audio playback. Watch the logs for underruns, overruns and stalls.

Core 0 owns TinyUSB, HID/CDC control parsing, buttons, OLED, and the app-facing status response. Core 0 prepares coefficient banks for all four sample rates. Core 1 consumes snapshots at DMA boundaries. See [PEQ review](PEQ_REVIEW.md).

CDC carries firmware diagnostics and rejects PEQ control commands. Open the CDC COM port at any baud rate; USB CDC does not use the selected baud rate for its USB data rate.

## Controller app

The interactive controller is `tools/Controller/peq_controller.html`. It displays each filter curve and the combined response; drag a numbered graph node to change that band's frequency and gain. Use the mouse wheel over a node to change Q. Sliders, type selectors, and numeric fields edit the same band values. Device telemetry is polled every 2.5 seconds. Updates appear in the graph immediately and are coalesced into live HID reports. `tools/Controller/peq_controller.py` is a dependency-free local HTTP launcher for the page:

```powershell
py tools/Controller/peq_controller.py
```

This opens `http://127.0.0.1:8765`, a secure localhost context accepted by WebHID in supported browsers. Keep the terminal window open while using the page.

A native Windows client can use the same 64-byte reports through the Windows HID APIs or HIDAPI; no firmware protocol change is required. The current app is WebHID-based and no separate native Windows app is included.

## 64-byte packet smoke test

To test without the app, use Chrome or Edge on Windows, open DevTools on a secure context (`http://localhost` or HTTPS), and run:

```js
const [dac] = await navigator.hid.requestDevice({
  filters: [{ vendorId: 0xCAFE, productId: 0xDACC, usagePage: 0xFF00 }]
});
await dac.open();
dac.addEventListener("inputreport", event => {
  const data = new Uint8Array(event.data.buffer, event.data.byteOffset, event.data.byteLength);
  console.log("HID reply", event.reportId, data.byteLength, [...data.slice(0, 15)]);
});
const request = new Uint8Array(64);
request[0] = 1; // protocol version
request[1] = 1; // GET_INFO
request[2] = 7; // sequence
await dac.sendReport(0, request);
```

The reply should report `reportId` 0, length 64, opcode `0x81`, sequence 7, success status 0, EQ state, and sample rate. Test GET_BAND by setting `request[1] = 2` and `request[3] = 0`, then sending another 64-byte report. A SET_BAND test can be verified by issuing SET_BAND and then GET_BAND for that index. GET_STATUS uses opcode `0x05`; it returns Core 0 and Core 1 work percentages and signed temperature in centi-degrees Celsius.

WebHID is supported in desktop Chromium browsers. Current Android support is narrower: Chrome 158 requires Android 17/API 37 or later; older Android devices will need a native HID app or another transport. See [Chrome's WebHID Android release note](https://chromeenterprise.google/resources/release-notes/?featId=5183481574850560&ver=158) and [MDN WebHID compatibility notes](https://developer.mozilla.org/en-US/docs/Web/API/WebHID_API).
