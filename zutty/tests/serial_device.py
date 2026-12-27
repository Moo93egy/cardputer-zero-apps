#!/usr/bin/env python3
"""A pretend switch console on a pseudo terminal, linked as <path>. It talks at one speed: when the port is set to
another one, both directions turn into garbage. Usage: serial_device.py <path> [speed] [banner file]"""
import array, fcntl, os, pty, select, sys, termios, time

path, speed = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 19200
TCGETS2 = 0x802C542A


def port_speed(fd):
    b = array.array("I", [0] * 11)  # struct termios2: four flags, line + 19 control characters, two speeds
    fcntl.ioctl(fd, TCGETS2, b)
    return b[10]


def plug():
    m, s = pty.openpty()
    a = termios.tcgetattr(s)
    a[3] &= ~(termios.ECHO | termios.ICANON | termios.ISIG)
    a[0] &= ~termios.ICRNL
    a[1] &= ~termios.OPOST
    termios.tcsetattr(s, termios.TCSANOW, a)
    if os.path.lexists(path):
        os.unlink(path)
    os.symlink(os.ttyname(s), path)
    return m, s


m, s = plug()
line = b""
while True:
    if not select.select([m], [], [], 60)[0]:
        continue
    data = os.read(m, 1024)
    if port_speed(m) != speed:
        os.write(m, bytes((b * 91 + 128 + i * 57) % 256 | 0x80 for i, b in enumerate(data * 4)))
        continue
    out = b""
    for b in data:
        if b in (8, 127):
            if line:
                line, out = line[:-1], out + b"\b \b"
        elif b != 13:
            line += bytes([b])
            out += bytes([b])
        else:
            cmd, line = line.decode("latin1").strip(), b""
            out += b"\r\n"
            if cmd == "show version":
                out += b"Demo switch 1.0, 8 ports, up 3 days\r\n"
            elif cmd == "show ports":
                out += b"Port  Link  Speed  Name\r\n"
                for i, (l, v, n) in enumerate([("up", "1000", "uplink"), ("up", "100", "plc-1"), ("down", "-", ""), ("up", "100", "hmi")]):
                    c = b"32" if l == "up" else b"31"
                    out += b"%-5d \x1b[%sm%-5s\x1b[0m %-6s %s\r\n" % (i + 1, c, l.encode(), v.encode(), n.encode())
            elif cmd == "show system":  # the way real switches write it: for 80 columns, values right after 44 columns of dots
                for n, v in [("Description", "Demo switch"), ("Device", "Demonstration Rail Switch"), ("Name", "press-line-4"), ("Location", "Hall 2, cabinet 14, behind the press"), ("Up time", "12 days 3 hours")]:
                    out += (n.ljust(44, ".") + v).encode() + b"\r\n"
                out += b"Port   Name        Link   Speed   Duplex   Flow    VLAN   Description     State\r\n" + b"-" * 80 + b"\r\n"
                for i in range(1, 9):
                    out += b"1/%-4d port-%-6d up     1000    full     off     %-6d machine %-7d forward\r\n" % (i, i, 10 * i, i)
            elif cmd == "unplug":
                os.write(m, out)
                time.sleep(0.2)
                os.unlink(path)
                os.close(m), os.close(s)
                time.sleep(1.5)
                m, s = plug()
                break
            elif cmd:
                out += b"unknown: " + cmd.encode("latin1") + b"\r\n"
            out += b"switch> "
    else:
        os.write(m, out)
