#!/usr/bin/env python3
"""A local stand-in for all services, for testing the real HTTP code without a homelab.

Serves assets/demo over HTTP: GET/POST http://127.0.0.1:8099/<service>/<path> answers with
assets/demo/<service>/<fixture name>.json, the same mapping the demo mode uses. Point a config
at it (see tools/mock-config.json) and run:  labdash --config tools/mock-config.json

It also plays the sign-in of the Services screen (user "root"/"sam"/"truenas_admin", password
"secret"; 2FA code 123456 when the password is "secret2fa"; for Wazuh "wazuh" and "admin", for Hermes
the key "secret"), and the websocket APIs:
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
import time
import urllib.parse

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "demo")


def fill_times(text):
    """Sample times relative to now, like fill_fixture_times in src/core/http.cpp."""
    def one(m):
        t = int(time.time()) + int(m.group(2) or 0)
        if m.group(1) == "iso":
            return time.strftime('"%Y-%m-%dT%H:%M:%SZ"', time.gmtime(t))
        return str(t * 1000 if m.group(1) == "mil" else t)
    return re.sub(r'"@(now|mil|iso)([+-]\d+)?"', one, text)


def load(path):
    with open(path) as f:
        return json.loads(fill_times(f.read()))


def fixture_name(path):
    m = re.match(r"/api/history/period/.*[?&]filter_entity_id=([^&]*)", path)
    if m:
        path = "/api/history/" + m.group(1)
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
JELLYFIN_KEYS = {"x": "mock config"}
WAZUH_USERS = {"wazuh": {"id": 1, "password": "secret", "roles": [1]}, "labdash": {"id": 2, "password": "x", "roles": [2]}}
INDEXER_USERS = {"admin": "secret", "labdash": "x"}
INDEXER_ROLES = {}
JWTS = {}  # Wazuh token -> user; a token works 3 times, so that renewing it gets tested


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
                                             "result": load(f)}))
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
                    result = load(f)
                else:
                    self.ws_send(json.dumps({"jsonrpc": "2.0", "id": rid, "error": {
                        "code": -32601, "message": "Method does not exist"}}))
                    continue
            # Big answers arrive in pieces on real servers; send this one in two frames.
            text = json.dumps({"jsonrpc": "2.0", "id": rid, "result": result})
            half = len(text) // 2
            n = struct.pack(">BH", 126, half) if half < 65536 else struct.pack(">BQ", 127, half)
            self.wfile.write(b"\x01" + n + text[:half].encode())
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

    def basic(self):
        kind, _, value = self.headers.get("Authorization", "").partition(" ")
        return tuple(base64.b64decode(value).decode().split(":", 1)) if kind == "Basic" else (None, None)

    # --- Jellyfin 12: only "Authorization: MediaBrowser ..." counts ---
    def jellyfin(self, rest, query):
        auth = dict(re.findall(r'(\w+)="([^"]*)"', self.headers.get("Authorization", "")))
        token = auth.get("Token")
        if rest == "/System/Info/Public":
            return None
        if rest == "/Users/AuthenticateByName":
            form = json.loads(self.body)
            if not all(auth.get(k) for k in ("Client", "Device", "DeviceId", "Version")):
                return send_json(self, 400, {})
            if form.get("Pw") != "secret":
                return send_json(self, 401, {})
            return send_json(self, 200, {"AccessToken": "session-" + form["Username"],
                                         "User": {"Policy": {"IsAdministrator": form["Username"] == "root"}}})
        admin = token in JELLYFIN_KEYS or token == "session-root"
        if not admin and token != "session-sam":
            return send_json(self, 401, {})
        if not admin and rest in ("/Auth/Keys", "/ScheduledTasks", "/System/Info/Storage"):
            return send_json(self, 403, {})
        if rest == "/Auth/Keys" and self.command == "POST":  # the older versions' empty answer
            JELLYFIN_KEYS["key-%d" % len(JELLYFIN_KEYS)] = query["app"]
            self.send_response(204)
            self.end_headers()
            return True
        if rest == "/Auth/Keys":
            return send_json(self, 200, {"Items": [{"AccessToken": k, "AppName": v, "DateCreated": f"2026-01-0{i + 1}T00:00:00Z"}
                                                   for i, (k, v) in enumerate(JELLYFIN_KEYS.items())]})
        if rest == "/Sessions/Logout":
            return send_json(self, 200, {})
        return None

    # --- Wazuh server API ---
    def wazuh(self, rest, query):
        if rest == "/security/user/authenticate":
            user, password = self.basic()
            if user not in WAZUH_USERS or WAZUH_USERS[user]["password"] != password:
                return send_json(self, 401, {"title": "Unauthorized", "detail": "Invalid credentials"})
            token = "jwt-%d" % (len(JWTS) + 1)
            JWTS[token] = [user, 3 if user != "wazuh" else 99]
            body = token.encode()
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return True
        jwt = JWTS.get(self.headers.get("Authorization", "").replace("Bearer ", ""))
        if not jwt or jwt[1] <= 0:
            return send_json(self, 401, {"title": "Unauthorized", "detail": "Invalid token"})
        jwt[1] -= 1
        roles = WAZUH_USERS[jwt[0]]["roles"]
        if not roles:
            return send_json(self, 403, {"title": "Permission Denied", "detail": "Permission denied"})

        def items(x):
            return send_json(self, 200, {"data": {"affected_items": x, "failed_items": []}, "error": 0})
        if rest.startswith("/security/") and 1 not in roles:
            return send_json(self, 403, {"title": "Permission Denied", "detail": "Permission denied"})
        if rest == "/security/roles":
            return items([{"id": 1, "name": "administrator"}, {"id": 2, "name": "readonly"}])
        m = re.match(r"/security/users(?:/(\d+)(/roles)?)?$", rest)
        if not m:
            return None
        by_id = {str(u["id"]): u for u in WAZUH_USERS.values()}
        if self.command == "GET":
            return items([{"id": u["id"], "username": n} for n, u in WAZUH_USERS.items()])
        if m.group(2):
            by_id[m.group(1)]["roles"].append(int(query["role_ids"]))
            return items([{"id": int(m.group(1))}])
        password = json.loads(self.body).get("password", "")
        if len(password) < 8 or not all(re.search(p, password) for p in (r"\d", "[a-z]", "[A-Z]", r"\W")):
            return send_json(self, 400, {"title": "Bad Request", "detail": "Insecure user password provided"})
        if m.group(1):
            by_id[m.group(1)]["password"] = password
            return items([{"id": int(m.group(1))}])
        user = {"id": 100 + len(WAZUH_USERS), "password": password, "roles": []}
        WAZUH_USERS[json.loads(self.body)["username"]] = user
        return items([{"id": user["id"]}])

    # --- Wazuh indexer (OpenSearch) ---
    def indexer(self, rest):
        user, password = self.basic()
        if INDEXER_USERS.get(user) != password or user is None:
            return send_json(self, 401, {})
        if rest == "/":
            return send_json(self, 200, {"name": "node-1", "version": {"distribution": "opensearch"}})
        m = re.match(r"/_plugins/_security/api/(roles|internalusers)/(.+)$", rest)
        if m and self.command == "PUT":
            if user != "admin":
                return send_json(self, 403, {"status": "FORBIDDEN", "message": "No permission"})
            body = json.loads(self.body)
            if m.group(1) == "roles":
                assert isinstance(body["index_permissions"], list) and body["index_permissions"][0]["allowed_actions"] == ["read"]
                assert body["cluster_permissions"] == ["cluster_composite_ops_ro"]
                INDEXER_ROLES[m.group(2)] = body
            else:
                assert all(r in INDEXER_ROLES for r in body["opendistro_security_roles"])
                INDEXER_USERS[m.group(2)] = body["password"]
            return send_json(self, 201, {"status": "CREATED"})
        if rest.endswith("/_search"):
            body = json.loads(self.body)
            if "alerts" in rest:
                assert body["query"]["range"]["timestamp"]["gte"] == "now-24h", body
                assert body["aggs"]["high"]["filter"] == {"range": {"rule.level": {"gte": 12}}}, body
                assert body["aggs"]["high"]["aggs"]["rules"]["terms"]["field"] == "rule.description", body
                assert body["aggs"]["hours"]["date_histogram"]["extended_bounds"] == {"min": "now-24h", "max": "now"}, body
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
        path = rest.split("?")[0]
        query = dict(urllib.parse.parse_qsl(urllib.parse.urlparse(rest).query))
        if service == "jellyfin" and self.jellyfin(path, query) is not None:
            return
        if service == "wazuh" and self.wazuh(path, query) is not None:
            return
        if service == "wazuh-indexer" and self.indexer(path) is not None:
            return
        if service == "hermes" and self.headers.get("Authorization") not in ("Bearer x", "Bearer secret"):
            return send_json(self, 401, {"error": {"message": "Invalid gateway API key (API_SERVER_KEY)"}})
        name = fixture_name(rest)
        for f in (f"{name}.{self.command}.json", f"{name}.json"):
            full = os.path.join(ROOT, service, f)
            if os.path.isfile(full):
                body = fill_times(open(full).read()).encode()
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
