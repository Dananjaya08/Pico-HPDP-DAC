# Pico DAC CDC PEQ protocol

The `feature/peq` firmware accepts newline-delimited JSON commands over its USB CDC-ACM serial port while UAC2 playback remains available. The temporary development VID/PID is `CAFE:DACC`; Windows assigns the CDC interface a COM port.

Commands:

```json
{"cmd":"get_state"}
{"cmd":"set_enabled","enabled":true}
{"cmd":"set_band","index":0,"frequency_hz":1000,"gain_db":3,"q":1,"enabled":true}
```

End every command with LF (`\n`). Replies are newline-delimited JSON. `get_state` returns one state object, ten band objects, then `{"type":"done"}`. Mutations reply `{"ok":true}` or `{"ok":false,"error":"..."}`. Band indices are 0–9, frequency is 20 Hz to below 49% of the current sample rate, gain is -12 to +12 dB, and Q is 0.3 to 10. Values are volatile and reset on power cycle.

## Desktop controller

`peq_controller.py` uses Python 3, built-in Tkinter, and `pyserial`. Install the dependency and launch:

```powershell
py -m pip install -r requirements.txt
py peq_controller.py
```

Flash the PEQ firmware, select its CDC COM port, and connect. The app shows all ten filters and a response graph, and sends changes live. `Flat` sets all band gains to 0 dB. This initial controller does not save presets.

## Connection diagnostics

The app's USB CDC terminal logs port discovery/open, each JSON command written, write byte counts, each raw reply line, and read timeouts/errors. For firmware-side diagnostics, connect a 3.3 V USB-UART adapter at 115200 8N1: GP0/UART TX to adapter RX, GP1/UART RX to adapter TX, and common GND. The once-per-second UART stats include:

- `cdc_rx_lines`: newline-terminated commands received by firmware.
- `cdc_tx_bytes`: reply bytes copied into TinyUSB's CDC transmit buffer.
- `cdc_tx_pending`: reply bytes still waiting in the firmware queue.
- `cdc_tx_queue_drops`: reply lines rejected because the firmware queue was full.

If the app shows TX but no RX, compare these counters after the request. An unchanged `cdc_rx_lines` points to the selected COM port or USB input path. Rising `cdc_tx_bytes` with no app RX points to the host-side read/port selection. A nonzero pending count with no progress indicates the CDC transmit side is not draining.
