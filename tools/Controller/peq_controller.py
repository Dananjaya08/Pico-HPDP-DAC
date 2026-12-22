# SPDX-License-Identifier: GPL-3.0-only
"""Serve the WebHID PEQ controller on localhost and open it in the browser."""

from functools import partial
from http.client import HTTPConnection, HTTPException
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import webbrowser


ROOT = Path(__file__).resolve().parent
PAGE = "http://127.0.0.1:8765/peq_controller.html"


class QuietHandler(SimpleHTTPRequestHandler):
    def log_message(self, format, *args):
        print("[web] " + format % args)


def existing_page():
    # An older server started from the repository root can still serve the moved page.
    expected = (ROOT / "peq_controller.html").read_bytes()
    for path in ("/peq_controller.html", "/tools/Controller/peq_controller.html"):
        conn = HTTPConnection("127.0.0.1", 8765, timeout=1)
        try:
            conn.request("GET", path)
            response = conn.getresponse()
            if response.status == 200 and response.read(len(expected) + 1) == expected:
                return "http://127.0.0.1:8765" + path
        except ConnectionRefusedError:
            return None
        except (OSError, HTTPException):
            continue
        finally:
            conn.close()
    return None


def main():
    page = existing_page()
    if page:
        webbrowser.open(page)
        return
    handler = partial(QuietHandler, directory=str(ROOT))
    try:
        server = ThreadingHTTPServer(("127.0.0.1", 8765), handler)
    except OSError:
        input("Cannot start the controller on port 8765. Close the conflicting server and press Enter.")
        return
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
