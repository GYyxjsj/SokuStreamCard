#!/usr/bin/env python3
"""Local mock of https://soku.cleista.cc/api/v1/ratings/players for SokuStreamCard tests.

Usage: python mock_rating_server.py <port> <request_log_path>
Behavior is chosen by the requested names:
  uuz      -> rating 1092 (rd 45.5, name 'uuz')
  liu      -> rating 1048
  newname  -> rating 1000
  slow     -> sleep 2.5s then answer 1000
  http500  -> HTTP 500
  badjson  -> HTTP 200 with non-JSON body
  no_rating-> player object without numeric rating
  others   -> notFound
"""
import json
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

RATINGS = {
    "uuz": (1092.0, 45.5, "uuz"),
    "liu": (1048.0, 60.0, "liu"),
    "newname": (1000.0, 80.0, "newname"),
    "slow": (1000.0, 80.0, "slow"),
}

LOG_PATH = sys.argv[2] if len(sys.argv) > 2 else None


def log_request(models):
    if not LOG_PATH:
        return
    with open(LOG_PATH, "a", encoding="utf-8") as f:
        f.write(json.dumps(models, ensure_ascii=False) + "\n")


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):  # silence stderr spam
        pass

    def _send(self, code, body_bytes):
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body_bytes)))
        self.end_headers()
        self.wfile.write(body_bytes)

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length) if length else b""
        try:
            req = json.loads(raw.decode("utf-8", "replace"))
        except Exception:
            req = {}
        names = req.get("names", []) if isinstance(req, dict) else []
        log_request({"names": names, "path": self.path, "t": round(time.time(), 3)})

        if "http500" in names:
            self._send(500, b'{"error":"boom"}')
            return
        if "badjson" in names:
            self._send(200, b"this is not json")
            return
        if "slow" in names:
            time.sleep(2.5)
            players = [{"query": "slow", "name": "slow", "rating": 1000.0, "rd": 80.0}]
            self._send(200, json.dumps({"players": players, "notFound": []}).encode("utf-8"))
            return

        players, not_found = [], []
        for n in names:
            if n == "no_rating":
                players.append({"query": n, "name": n})
            elif n in RATINGS:
                r, rd, disp = RATINGS[n]
                players.append({"query": n, "name": disp, "rating": r, "rd": rd})
            else:
                not_found.append(n)
        body = json.dumps({"players": players, "notFound": not_found}).encode("utf-8")
        self._send(200, body)


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 18231
    srv = ThreadingHTTPServer(("127.0.0.1", port), Handler)
    print("mock rating server on 127.0.0.1:%d" % port, flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()