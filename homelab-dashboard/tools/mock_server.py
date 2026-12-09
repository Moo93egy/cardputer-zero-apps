#!/usr/bin/env python3
"""A local stand-in for all services, for testing the real HTTP code without a homelab.

Serves assets/demo over HTTP: GET/POST http://127.0.0.1:8099/<service>/<path> answers with
assets/demo/<service>/<fixture name>.json, the same mapping the demo mode uses. Point a config
at it (see tools/mock-config.json) and run:  labdash --config tools/mock-config.json
"""
import http.server
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "demo")


def fixture_name(path):
    p = path.split("?", 1)[0].strip("/")
    name = re.sub(r"[^A-Za-z0-9.\-]", "_", p)
    return name or "index"


class Handler(http.server.BaseHTTPRequestHandler):
    def answer(self):
        parts = self.path.lstrip("/").split("/", 1)
        service, rest = parts[0], "/" + (parts[1] if len(parts) > 1 else "")
        name = fixture_name(rest)
        for f in (f"{name}.{self.command}.json", f"{name}.json"):
            full = os.path.join(ROOT, service, f)
            if os.path.isfile(full):
                body = open(full, "rb").read()
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                if service == "qbit" and "auth/login" in rest:
                    self.send_header("Set-Cookie", "SID=mock; HttpOnly; path=/")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
                return
        self.send_response(404)
        self.end_headers()

    def do_GET(self):
        self.answer()

    def do_POST(self):
        self.rfile.read(int(self.headers.get("Content-Length", 0) or 0))
        self.answer()


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8099
    print(f"mock services on http://127.0.0.1:{port}/<service>/...")
    http.server.ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
