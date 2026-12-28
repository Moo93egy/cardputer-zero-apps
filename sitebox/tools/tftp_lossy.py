#!/usr/bin/env python3
"""A TFTP client on a bad cable: it ignores some packets the first time they come, and repeats others.
Usage: tftp_lossy.py <address> get|put <remote> <local>"""
import socket
import struct
import sys

server, way, remote, local = sys.argv[1:]
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.settimeout(4)
lost = set()


def receive():
    """The next packet; every fourth block is lost once."""
    while True:
        d, a = s.recvfrom(2048)
        op, n = struct.unpack("!HH", d[:4])
        if op == 5:
            sys.exit(d[4:].decode())
        if n % 4 == 2 and n not in lost:
            lost.add(n)
            continue
        return n, d[4:], a


s.sendto(struct.pack("!H", 1 if way == "get" else 2) + remote.encode() + b"\0octet\0", (server, 69))
if way == "get":
    out, want = b"", 1
    while True:
        n, data, a = receive()
        s.sendto(struct.pack("!HH", 4, n), a)
        if n % 5 == 0:
            s.sendto(struct.pack("!HH", 4, n), a)  # an answer that comes twice
        if n == want:
            out, want = out + data, want + 1
            if len(data) < 512:
                break
    open(local, "wb").write(out)
else:
    data = open(local, "rb").read()
    n, _, a = receive()
    for i in range(len(data) // 512 + 1):
        packet = struct.pack("!HH", 3, i + 1) + data[i * 512:i * 512 + 512]
        s.sendto(packet, a)
        if i % 5 == 0:
            s.sendto(packet, a)
        while receive()[0] != i + 1:
            pass
