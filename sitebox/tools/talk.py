#!/usr/bin/env python3
"""Sends stdin to a TCP port and prints what comes back. Usage: talk.py <address> <port>"""
import socket
import sys

s = socket.create_connection((sys.argv[1], int(sys.argv[2])), 5)
s.sendall(sys.stdin.buffer.read())
s.settimeout(3)
while True:
    d = s.recv(4096)
    if not d:
        break
    sys.stdout.write(d.decode(errors="replace"))
