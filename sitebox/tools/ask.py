#!/usr/bin/env python3
"""Talks to siteboxd over its socket, for the tests. Usage: ask.py <socket> status [service] | switch <service> on|off |
set key=value... | device <mac> <name> <ip> | devices | transfers | askers | messages"""
import json
import socket
import sys


def call(request):
    s = socket.socket(socket.AF_UNIX)
    s.settimeout(10)
    s.connect(sys.argv[1])
    s.sendall(json.dumps(request).encode() + b"\n")
    data = b""
    while not data.endswith(b"\n"):
        part = s.recv(65536)
        if not part:
            sys.exit("no answer")
        data += part
    return json.loads(data)


def change(edit):
    c = call({"do": "config"})["config"]
    edit(c)
    return call({"do": "set", "config": c})


what, args = sys.argv[2], sys.argv[3:]
if what == "switch":
    r = call({"do": "switch", "service": args[0], "on": args[1] == "on"})
elif what == "set":
    r = change(lambda c: c.update(a.split("=", 1) for a in args))
elif what == "device":
    r = change(lambda c: c["devices"].append(dict(zip(("mac", "name", "ip"), args))))
else:
    r = call({"do": what})
if not r.get("ok"):
    sys.exit(json.dumps(r))
if what in ("devices", "transfers", "askers", "messages"):
    for line in r[what]:
        print(json.dumps(line))
else:
    print(json.dumps(r[args[0]] if what == "status" and args else r))
