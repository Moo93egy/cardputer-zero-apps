#!/usr/bin/env python3
"""A local stand-in for all services, for testing the real HTTP code without a homelab.

Serves assets/demo over HTTP: GET/POST http://127.0.0.1:8099/<service>/<path> answers with
assets/demo/<service>/<fixture name>.json, the same mapping the demo mode uses. Point a config
at it (see tools/mock-config.json) and run:  labdash --config tools/mock-config.json

It also plays the sign-in of the Services screen (user "root"/"sam"/"truenas_admin", password
"secret"; 2FA code 123456 when the password is "secret2fa"), and the websocket APIs:
  .../api/websocket   Home Assistant (auth, then answers ws_<type>.json)
  .../api/current     TrueNAS JSON-RPC 2.0 (answers rpc_<method>.json)
Try:  labdash --add proxmox   with the address http://127.0.0.1:8099/pve
Pass --tls CERT KEY to serve https/wss instead.
"""
import base64
import hashlib
import http.server
import json
import os
import re
import ssl
import struct
import sys
import urllib.parse

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "demo")


def fixture_name(path):
    p = path.split("?", 1)[0].strip("/")
    name = re.sub(r"[^A-Za-z0-9.\-]", "_", p)
    return name or "index"


def send_json(h, code, obj):
    body = json.dumps(obj).encode()
    h.send_response(code)
    h.send_header("Content-Type", "application/json")
    h.send_header("Content-Length", str(len(body)))
    h.end_headers()
    h.wfile.write(body)
    return True


TOKENS = {}  # Proxmox tokens made by the sign-in: full id -> secret


class Handler(http.server.BaseHTTPRequestHandler):
    # --- websocket (RFC 6455, enough for text messages) ---
    def ws_recv(self):
        head = self.rfile.read(2)
        if len(head) < 2:
            return None
        op, n = head[0] & 0x0F, head[1] & 0x7F
        if n == 126:
            n = struct.unpack(">H", self.rfile.read(2))[0]
        elif n == 127:
            n = struct.unpack(">Q", self.rfile.read(8))[0]
        mask = self.rfile.read(4) if head[1] & 0x80 else b"\0\0\0\0"
        data = bytes(b ^ mask[i % 4] for i, b in enumerate(self.rfile.read(n)))
        if op == 8:
            return None
        if op == 9:
            self.ws_send(data, 10)
            return self.ws_recv()
        return data.decode()

    def ws_send(self, text, op=1):
        data = text.encode() if isinstance(text, str) else text
        n = len(data)
        head = bytes([0x80 | op])
        if n < 126:
            head += bytes([n])
        elif n < 65536:
            head += bytes([126]) + struct.pack(">H", n)
        else:
            head += bytes([127]) + struct.pack(">Q", n)
        self.wfile.write(head + data)
        self.wfile.flush()

    def websocket(self, service, path):
        key = self.headers.get("Sec-WebSocket-Key", "")
        accept = base64.b64encode(hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest())
        self.wfile.write(b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                         b"Sec-WebSocket-Accept: " + accept + b"\r\n\r\n")
        self.wfile.flush()
        self.close_connection = True
        folder = os.path.join(ROOT, service)
        if path.endswith("/api/websocket"):
            self.ws_send(json.dumps({"type": "auth_required", "ha_version": "mock"}))
            authed = False
            while (msg := self.ws_recv()) is not None:
                m = json.loads(msg)
                if m.get("type") == "auth":
                    authed = m.get("access_token") == "demo-access"
                    self.ws_send(json.dumps({"type": "auth_ok" if authed else "auth_invalid"}))
                    continue
                f = os.path.join(folder, "ws_" + m.get("type", "").replace("/", "_") + ".json")
                if authed and os.path.isfile(f):
                    self.ws_send(json.dumps({"id": m.get("id"), "type": "result", "success": True,
                                             "result": json.load(open(f))}))
                else:
                    self.ws_send(json.dumps({"id": m.get("id"), "type": "result", "success": False,
                                             "error": {"code": "unknown_command", "message": "Unknown command."}}))
            return
        # TrueNAS JSON-RPC: sign in first, with the password, the demo key or a key made here.
        authed, otp_pending = False, False
        while (msg := self.ws_recv()) is not None:
            m = json.loads(msg)
            method, params, rid = m.get("method"), m.get("params") or [], m.get("id")
            # A notification first, like the real server sends events.
            self.ws_send(json.dumps({"jsonrpc": "2.0", "method": "collection_update", "params": {"msg": "added"}}))
            result = None
            if method == "auth.login_ex":
                p = params[0] if params else {}
                mech = p.get("mechanism")
                if mech == "PASSWORD_PLAIN" and p.get("password") == "secret2fa":
                    otp_pending = True
                    result = {"response_type": "OTP_REQUIRED", "username": p.get("username")}
                elif mech == "OTP_TOKEN" and otp_pending:
                    authed = p.get("otp_token") == "123456"
                    result = {"response_type": "SUCCESS" if authed else "AUTH_ERR"}
                else:
                    authed = (mech == "PASSWORD_PLAIN" and p.get("password") == "secret") or \
                             (mech == "API_KEY_PLAIN" and p.get("api_key") in ("7-demokey", "x"))
                    result = {"response_type": "SUCCESS" if authed else "AUTH_ERR"}
            elif not authed:
                self.ws_send(json.dumps({"jsonrpc": "2.0", "id": rid, "error": {
                    "code": -32001, "message": "Not authenticated", "data": {"reason": "Not authenticated"}}}))
                continue
            else:
                f = os.path.join(folder, "rpc_" + method + ".json")
                if os.path.isfile(f):
                    result = json.load(open(f))
                else:
                    self.ws_send(json.dumps({"jsonrpc": "2.0", "id": rid, "error": {
                        "code": -32601, "message": "Method does not exist"}}))
                    continue
            # Big answers arrive in pieces on real servers; send this one in two frames.
            text = json.dumps({"jsonrpc": "2.0", "id": rid, "result": result})
            half = len(text) // 2
            self.wfile.write(bytes([0x01, 126]) + struct.pack(">H", half) + text[:half].encode())
            self.ws_send(text[half:], 0)

    # --- Proxmox sign-in ---
    def proxmox(self, rest, form):
        if rest == "/api2/json/access/ticket":
            if form.get("username") == "root@pam" and form.get("password") == "secret":
                return send_json(self, 200, {"data": {"ticket": "PVE:ok", "CSRFPreventionToken": "csrf",
                                                      "username": "root@pam"}})
            if form.get("username") == "root@pam" and form.get("password") == "secret2fa":
                return send_json(self, 200, {"data": {"ticket": "PVE:!tfa!x", "NeedTFA": 1, "username": "root@pam"}})
            if form.get("password") == "totp:123456" and form.get("tfa-challenge") == "PVE:!tfa!x":
                return send_json(self, 200, {"data": {"ticket": "PVE:ok", "CSRFPreventionToken": "csrf",
                                                      "username": "root@pam"}})
            return send_json(self, 401, {"data": None})
        if rest.startswith("/api2/json/access/") and self.headers.get("CSRFPreventionToken") != "csrf":
            return send_json(self, 401, {"data": None, "message": "permission denied - invalid csrf token"})
        m = re.match(r"/api2/json/access/users/([^/]+)/token/([^/]+)$", rest)
        if m:
            full = f"{urllib.parse.unquote(m.group(1))}!{m.group(2)}"
            if self.command == "DELETE":
                TOKENS.pop(full, None)
                return send_json(self, 200, {"data": None})
            if full in TOKENS:
                return send_json(self, 500, {"data": None, "message": f"Token '{full}' already exists.\n"})
            TOKENS[full] = "mock-secret-" + str(len(TOKENS) + 1)
            return send_json(self, 200, {"data": {"full-tokenid": full, "value": TOKENS[full], "info": {}}})
        if rest == "/api2/json/access/acl":
            return send_json(self, 200, {"data": None})
        if rest == "/api2/json/cluster/status":
            return send_json(self, 200, {"data": [{"type": "cluster", "name": "mocklab"}, {"type": "node", "name": "pve1"}]})
        return None

    def answer(self):
        parts = self.path.lstrip("/").split("/", 1)
        service, rest = parts[0], "/" + (parts[1] if len(parts) > 1 else "")
        if self.headers.get("Upgrade", "").lower() == "websocket":
            return self.websocket(service, rest.split("?")[0])
        if service == "pve":
            form = dict(urllib.parse.parse_qsl(getattr(self, "body", b"").decode()))
            if rest.startswith("/api2/json/cluster/resources"):
                auth = self.headers.get("Authorization", "")
                ok = auth == "PVEAPIToken=root@pam!dash=x" or any(
                    auth == f"PVEAPIToken={k}={v}" for k, v in TOKENS.items())
                if not ok:
                    return send_json(self, 401, {"data": None})
            elif self.proxmox(rest.split("?")[0], form) is not None or rest.startswith("/api2/json/access/"):
                return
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
        self.body = self.rfile.read(int(self.headers.get("Content-Length", 0) or 0))
        self.answer()

    do_PUT = do_POST
    do_DELETE = do_POST


if __name__ == "__main__":
    args = sys.argv[1:]
    tls = None
    if "--tls" in args:
        i = args.index("--tls")
        tls = args[i + 1:i + 3]
        del args[i:i + 3]
    port = int(args[0]) if args else 8099
    server = http.server.ThreadingHTTPServer(("127.0.0.1", port), Handler)
    if tls:
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(tls[0], tls[1])
        server.socket = ctx.wrap_socket(server.socket, server_side=True)
    print(f"mock services on http{'s' if tls else ''}://127.0.0.1:{port}/<service>/...")
    server.serve_forever()
