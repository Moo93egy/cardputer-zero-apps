#!/usr/bin/env python3
"""Tiny mock Jellyfin server for testing the real HTTP path (libcurl) on a computer.
Usage: tools/mock_jellyfin.py [port]   (user "demo", password "demo")"""
import json, sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

ITEMS = [{"Id": f"m{i}", "Name": f"Movie {i}", "Type": "Movie", "MediaType": "Video", "ParentId": "lib",
          "ProductionYear": 2000 + i, "RunTimeTicks": 6000 * 10**7, "UserData": {"Played": i % 3 == 0}} for i in range(1, 251)]

class H(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def send(self, code, obj=None):
        body = b"" if obj is None else json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    def authed(self):
        return 'Token="tok' in self.headers.get("Authorization", "")
    def do_GET(self):
        u = urlparse(self.path); q = {k.lower(): v[0] for k, v in parse_qs(u.query).items()}
        if u.path == "/System/Info/Public":
            return self.send(200, {"ServerName": "Mock", "Version": "10.10.3", "Id": "mock"})
        if not self.authed(): return self.send(401)
        if u.path == "/UserViews": return self.send(404)   # forces the legacy route
        if u.path == "/Users/u1/Views":
            return self.send(200, {"Items": [{"Id": "lib", "Name": "Films", "Type": "CollectionFolder", "CollectionType": "movies", "IsFolder": True}], "TotalRecordCount": 1})
        if u.path.endswith("/Items/Resume"): return self.send(200, {"Items": [], "TotalRecordCount": 0})
        if u.path == "/Shows/NextUp": return self.send(200, {"Items": None})   # junk on purpose
        if u.path in ("/Items", "/Users/u1/Items"):
            s = int(q.get("startindex", 0)); n = int(q.get("limit", 100))
            return self.send(200, {"Items": ITEMS[s:s+n], "TotalRecordCount": len(ITEMS), "StartIndex": s})
        return self.send(404)
    def do_POST(self):
        u = urlparse(self.path)
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)) or 0)
        if u.path == "/Users/AuthenticateByName":
            b = json.loads(body or b"{}")
            if b.get("Pw") != "demo": return self.send(401)
            return self.send(200, {"AccessToken": "tok", "User": {"Id": "u1", "Name": b.get("Username")}})
        return self.send(204)

ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1]) if len(sys.argv) > 1 else 8096), H).serve_forever()
