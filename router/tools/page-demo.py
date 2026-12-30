#!/usr/bin/env python3
"""Serves the web page with the demo's made-up network. Password: "demo password".
Usage: tools/page-demo.py [port] [build folder] [command to run meanwhile...]"""
import json, os, socket, subprocess, sys, tempfile, time

port = int(sys.argv[1]) if len(sys.argv) > 1 else 8099
build = sys.argv[2] if len(sys.argv) > 2 else "build/sim"
path = os.path.join(tempfile.mkdtemp(), "demo.sock")
demo = subprocess.Popen([build + "/zerorouter-demo", path])


def ask(**q):
    s = socket.socket(socket.AF_UNIX)
    s.connect(path)
    s.sendall(json.dumps(q).encode() + b"\n")
    return json.loads(s.makefile().readline())


while not os.path.exists(path):
    time.sleep(.05)
ask(do="password", password="demo password")
c = ask(do="config")["config"]
c["advanced"] = True
ask(do="set", config=c)
web = socket.socket()
web.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
web.bind(("127.0.0.1", port))
web.listen(16)
page = subprocess.Popen([build + "/zerorouter-web", path], preexec_fn=lambda: os.dup2(web.fileno(), 3), pass_fds=(3,))
code = 0
try:
    if len(sys.argv) > 3:
        # The graph needs some past.
        for _ in range(int(os.environ.get("DEMO_PAST", "30"))):
            ask(do="status")
            time.sleep(1)
        code = subprocess.call(sys.argv[3:])
    else:
        print(f"http://127.0.0.1:{port}  password: demo password")
        page.wait()
finally:
    page.terminate(), demo.terminate()
sys.exit(code)
