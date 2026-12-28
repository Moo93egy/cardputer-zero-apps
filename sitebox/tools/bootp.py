#!/usr/bin/env python3
"""Asks for an address by BOOTP, as drives and older controllers do. Usage: bootp.py <interface> <mac>"""
import os
import socket
import struct
import sys

s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_BINDTODEVICE, sys.argv[1].encode())
s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
s.bind(("", 68))
s.settimeout(1.5)
xid = os.urandom(4)
s.sendto(b"\1\1\6\0" + xid + bytes(20) + bytes.fromhex(sys.argv[2].replace(":", "")) + bytes(10 + 192 + 64), ("255.255.255.255", 67))
while True:
    try:
        d = s.recv(2048)
    except socket.timeout:
        sys.exit("no answer")
    if d[4:8] == xid:
        print(socket.inet_ntoa(d[16:20]))
        break
