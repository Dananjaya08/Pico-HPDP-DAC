# SPDX-License-Identifier: GPL-3.0-only
"""Serve the WebHID PEQ controller on localhost and open it in the browser."""

from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import webbrowser


ROOT = Path(__file__).resolve().parent
PAGE = "http://127.0.0.1:8765/peq_controller.html"


class QuietHandler(SimpleHTTPRequestHandler):
    def log_message(self, format, *args):
        print("[web] " + format % args)


def main():
    handler = partial(QuietHandler, directory=str(ROOT))
    server = ThreadingHTTPServer(("127.0.0.1", 8765), handler)
    print(f"Pico HPDP DAC PEQ controller: {PAGE}")
    print("Leave this window open while using the page. Press Ctrl+C to stop.")
    webbrowser.open(PAGE)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("Stopping local controller server.")
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
