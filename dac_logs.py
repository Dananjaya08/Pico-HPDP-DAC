# SPDX-License-Identifier: GPL-3.0-only
"""Follow the Pico HPDP DAC debug port across resets and UF2 flashes."""

import time

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    raise SystemExit("Install pySerial with python -m pip install pyserial")

DAC_ID = (0xCAFE, 0xDACC)


def follow(port):
    # Windows may leave a stale handle returning empty reads after reset.
    last_data = time.monotonic()
    while True:
        data = port.read(port.in_waiting or 1)
        if data:
            last_data = time.monotonic()
            print(data.decode("utf-8", errors="replace").replace("\r", ""), end="", flush=True)
        elif time.monotonic() - last_data >= 5:
            return "No logs for 5 seconds. Reconnecting..."


def main():
    print("Pico HPDP DAC logs | Leave open during flashing. Press Ctrl+C to stop.")
    previous = None
    while True:
        try:
            matches = [p.device for p in list_ports.comports()
                       if (p.vid, p.pid) == DAC_ID]
            if not matches:
                status = "Waiting for Pico HPDP DAC USB..."
            elif len(matches) > 1:
                status = "Multiple matching ports. Connect one DAC at a time."
            else:
                with serial.Serial(matches[0], 115200, timeout=0.25) as port:
                    print(f"\nConnected to {port.port}.")
                    previous = None
                    status = follow(port)
        except OSError as error:
            status = f"Port unavailable. Retrying automatically. {error}"
        if status != previous:
            print("\n" + status)
            previous = status
        time.sleep(0.5)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\nStopped.")
