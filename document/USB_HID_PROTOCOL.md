# Pico DAC PEQ Raw HID protocol

The `feature/peq` firmware exposes a vendor-defined HID interface with one 64-byte interrupt OUT report and one 64-byte interrupt IN report. The report interval is 1 ms. HID is interface 4, with OUT endpoint `0x02` and IN endpoint `0x82`. UAC2 remains on its existing endpoints; CDC debug endpoints are moved to avoid the HID endpoint pair.

Reports have no HID report ID. Send a 64-byte packet with WebHID report ID `0`. Unused bytes must be zero.

## Command packets

| Byte(s) | Meaning |
| --- | --- |
| 0 | Protocol version: `1` |
| 1 | Opcode: `0x01` GET_INFO, `0x02` GET_BAND, `0x03` SET_BAND, `0x04` SET_ENABLED |
| 2 | Host sequence number, echoed in reply |
| 3 onward | Command-specific fields below |

GET_BAND puts the zero-based band index in byte 3. SET_ENABLED puts 0 or 1 in byte 3. SET_BAND uses byte 3 for band index, bytes 4–7 for unsigned little-endian frequency in Hz, bytes 8–9 for signed little-endian gain in centi-dB, bytes 10–11 for unsigned little-endian Q in milli-units, and byte 12 for enabled (0 or 1).

## Reply packets

| Byte(s) | Meaning |
| --- | --- |
| 0 | Protocol version `1` |
| 1 | Request opcode with bit 7 set |
| 2 | Echoed sequence number |
| 3 | Status: `0` success, nonzero invalid/unsupported command |

GET_INFO returns EQ enabled at byte 4 and sample rate (uint32 little-endian) at bytes 5–8. GET_BAND returns band index at byte 4, frequency uint32 Hz at bytes 5–8, signed gain int16 centi-dB at bytes 9–10, Q uint16 milli-units at bytes 11–12, and enabled at byte 13. SET commands return status only.

HID OUT reports are copied to a small Core 0 to Core 1 queue. Core 1 validates and applies PEQ changes; coefficients use two banks and Core 0 eases to the new coefficients over 128 audio frames without resetting filter state. Global bypass also fades over 128 frames. Replies return over the HID IN endpoint. CDC remains available for debug and rejects PEQ control commands.

## Controller app

The interactive controller is `peq_controller.html`. It displays each filter curve and the combined response; drag a numbered graph node to change that band's frequency and gain. Use the mouse wheel over a node to change Q. Sliders and numeric fields edit the same band values. Updates appear in the graph immediately and are coalesced into live HID reports. `peq_controller.py` is a dependency-free local HTTP launcher for the page:

```powershell
py peq_controller.py
```

This opens `http://127.0.0.1:8765`, a secure localhost context accepted by WebHID in supported browsers. Keep the terminal window open while using the page.

A native Windows client can use the same 64-byte reports through the Windows HID APIs or HIDAPI; no firmware protocol change is required. The current app is WebHID-based and no separate native Windows app is included.

## 64-byte packet smoke test

To test without the app, use Chrome or Edge on Windows, open DevTools on a secure context (`http://localhost` or HTTPS), and run:

```js
const [dac] = await navigator.hid.requestDevice({
  filters: [{ vendorId: 0xCAFE, productId: 0xDACC }]
});
await dac.open();
dac.addEventListener("inputreport", event => {
  const data = new Uint8Array(event.data.buffer, event.data.byteOffset, event.data.byteLength);
  console.log("HID reply", event.reportId, data.byteLength, [...data.slice(0, 14)]);
});
const request = new Uint8Array(64);
request[0] = 1; // protocol version
request[1] = 1; // GET_INFO
request[2] = 7; // sequence
await dac.sendReport(0, request);
```

The reply should report `reportId` 0, length 64, opcode `0x81`, sequence 7, success status 0, EQ state, and sample rate. Test GET_BAND by setting `request[1] = 2` and `request[3] = 0`, then sending another 64-byte report. A SET_BAND test can be verified by issuing SET_BAND and then GET_BAND for that index.

WebHID is supported in desktop Chromium browsers. Current Android support is narrower: Chrome 158 requires Android 17/API 37 or later; older Android devices will need a native HID app or another transport. See [Chrome's WebHID Android release note](https://chromeenterprise.google/resources/release-notes/?featId=5183481574850560&ver=158) and [MDN WebHID compatibility notes](https://developer.mozilla.org/en-US/docs/Web/API/WebHID_API).
