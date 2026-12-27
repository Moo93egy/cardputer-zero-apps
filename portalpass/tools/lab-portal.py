#!/usr/bin/env python3
"""A pretend captive portal for tools/portal-lab.sh: its own name server and web pages, standard library only.
Usage: lab-portal.py <ip> <ip of the controller> <cert.pem> <key.pem> <mode>
Modes: form   a page whose form goes to http://ctl.lab
       cert   a page whose form goes to https://ctl.lab, with a self-made certificate
       script a page without a form: a script sends the sign-in to http://ctl.lab
       dead   the same, but the script asks a server that does not answer
User "worker", ID "4711"."""
import json, socket, ssl, struct, sys, threading, urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

IP, CTL, CERT, KEY, MODE = sys.argv[1:6]
signed_in = set()


def dns():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind((IP, 53))
    while True:
        q, who = s.recvfrom(1500)
        name, i = [], 12
        while q[i]:
            name.append(q[i + 1:i + 1 + q[i]].decode())
            i += q[i] + 1
        qtype = struct.unpack(">H", q[i + 1:i + 3])[0]
        ip = CTL if ".".join(name).lower() == "ctl.lab" else IP  # every other name leads to the portal
        head = q[:2] + b"\x81\x80\x00\x01" + (b"\x00\x01" if qtype == 1 else b"\x00\x00") + b"\x00\x00\x00\x00"
        answer = b"\xc0\x0c\x00\x01\x00\x01\x00\x00\x00\x05\x00\x04" + socket.inet_aton(ip) if qtype == 1 else b""
        s.sendto(head + q[12:i + 5] + answer, who)


FORM = """<html><head><title>Lab Works Wi-Fi</title></head><body><h1>Lab Works Wi-Fi</h1>%s
<form method=post action="%s"><p>Name <input name=user></p><p>ID <input type=password name=id></p>
<input type=hidden name=token value=8f14e45fceea167a5a36dedd4bea2543><input type=submit value="Log in"></form></body></html>"""
SCRIPT = """<html><head><title>Lab Works Wi-Fi</title></head><body><h1>Lab Works</h1><p>Name <input id=u></p><p>ID <input id=p type=password></p>
<div id=b tabindex=0 style="background:#246;color:#fff;padding:8px;width:90px">Log in</div><p id=m></p><script>
const go = () => fetch('%API%', {method: 'POST', body: JSON.stringify({user: u.value, id: p.value})})
  .then(r => r.json()).then(r => { m.textContent = r.ok ? 'Welcome, you are signed in' : 'Wrong name or ID'; });
b.onclick = go; b.onkeydown = e => { if (e.key == 'Enter') go(); };
</script></body></html>"""


# Like the page of a Cisco controller for visitors: the form has no address, a script fills the hidden boxes.
CISCO = """<html><head><title>Lab Works Guest Portal</title><script>
function submitAction() { const f = document.forms[0];
  if (!document.getElementById('ok').checked) { alert('Please accept the terms'); return; }
  f.redirect_url.value = location.href.split('redirect=')[1] || ''; 
  let user = f.lastname.value.replace(/[^a-z]/g, ''); if (user.length > 5) user = user.substring(0, 5);
  f.username.value = user + f.visitid.value; f.password.value = f.visitid.value;
  f.buttonClicked.value = 4; f.action = ''; f.submit(); }
</script></head><body>%s<form method="post" action="javascript:submitAction()">
<input type="hidden" name="buttonClicked" value="0"><input type="hidden" name="redirect_url" value=""><input type="hidden" name="err_flag" value="0">
<p>Last name: <input type="text" name="lastname"></p><p>Visitor ID: <input type="text" name="visitid"></p>
<p><input type="checkbox" id="ok"> I accept terms and conditions</p><input type="submit" name="Submit" value="Submit">
<input type="hidden" name="username"><input type="hidden" name="password"></form></body></html>"""


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def answer(self, code, body="", **headers):
        data = body.encode()
        self.send_response(code)
        for k, v in headers.items():
            self.send_header(k.replace("_", "-"), v)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        host = self.headers.get("Host", "")
        if self.client_address[0] in signed_in and "lab" not in host and IP not in host:
            if self.path == "/generate_204":
                return self.answer(204)
            return self.answer(200, "success\n")
        if MODE == "cisco" and IP not in host:
            return self.answer(302, Location="http://%s/login.html?redirect=http://%s%s" % (IP, host, self.path))
        if IP not in host:
            return self.answer(302, Location="http://%s/guest?mac=02-00-00-00-00-01&sid=1234567890abcdef1234" % IP)
        self.page("")

    def page(self, message):
        if MODE == "cisco":
            self.answer(200, CISCO % message)
        elif MODE in ("script", "dead"):
            self.answer(200, SCRIPT.replace("%API%", "http://gone.lab:81/api" if MODE == "dead" else "http://ctl.lab/api"))
        else:
            self.answer(200, FORM % (message, ("https" if MODE == "cert" else "http") + "://ctl.lab/login"))

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0))).decode()
        if MODE == "cisco":
            q = dict(urllib.parse.parse_qsl(body))
            ok = (q.get("username"), q.get("password"), q.get("buttonClicked")) == ("worke4711", "4711", "4") and q.get("redirect_url", "").startswith("http://")
        elif self.path == "/api":
            q = json.loads(body)
            ok = q == {"user": "worker", "id": "4711"}
        else:
            q = dict(urllib.parse.parse_qsl(body))
            ok = q.get("user") == "worker" and q.get("id") == "4711" and len(q.get("token", "")) == 32
        if ok:
            signed_in.add(self.client_address[0])
        if self.path == "/api":
            return self.answer(200, json.dumps({"ok": ok}), Access_Control_Allow_Origin="*")
        if ok:
            return self.answer(200, "<html><title>Welcome</title><body>Signed in</body></html>")
        self.page("<p>Login failed: wrong name or ID.</p>")


threading.Thread(target=dns, daemon=True).start()
tls = ThreadingHTTPServer((CTL, 443), Handler)
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
ctx.load_cert_chain(CERT, KEY)
tls.socket = ctx.wrap_socket(tls.socket, server_side=True)
threading.Thread(target=tls.serve_forever, daemon=True).start()
print("ready", flush=True)
ThreadingHTTPServer(("0.0.0.0", 80), Handler).serve_forever()
