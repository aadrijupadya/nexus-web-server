"""Controlled HTTP origin for the proxy demo and smoke tests."""

import itertools
import os
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

DELAY_SECONDS = float(os.environ.get("ORIGIN_DELAY_MS", "100")) / 1000
COUNTER = itertools.count(1)
COUNTER_LOCK = threading.Lock()


class OriginHandler(BaseHTTPRequestHandler):
    def do_GET(self):
        with COUNTER_LOCK:
            request_number = next(COUNTER)
        time.sleep(DELAY_SECONDS)
        payload = b"git-good proxy origin\n"
        self.send_response(200)
        self.send_header("Content-Type", "text/plain")
        self.send_header("Content-Length", str(len(payload)))
        self.send_header("Cache-Control", "public, max-age=60")
        self.send_header("X-Origin-Request", str(request_number))
        self.end_headers()
        self.wfile.write(payload)

    def log_message(self, _format, *_args):
        # The request target can contain user-provided query parameters.
        pass


if __name__ == "__main__":
    ThreadingHTTPServer(("0.0.0.0", 8081), OriginHandler).serve_forever()
