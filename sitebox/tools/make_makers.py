#!/usr/bin/env python3
"""Writes src/box/makers.inc: who makes the network hardware seen in automation, from the public IEEE list.
Usage: tools/make_makers.py [oui.txt] (Debian/Ubuntu package ieee-data)"""
import os
import re
import sys

MAKERS = [
    ("Hirschmann", r"hirschmann automation|^hirschmann$|richard hirschmann"),
    ("Belden", r"^belden"),
    ("Siemens", r"^siemens"),
    ("Phoenix Contact", r"^phoenix contact"),
    ("WAGO", r"^wago"),
    ("Beckhoff", r"^beckhoff"),
    ("Rockwell", r"^rockwell auto|^allen-brad"),
    ("Schneider", r"^schneider electric|^telemecanique|^square d|^modicon"),
    ("ABB", r"^abb "),
    ("Moxa", r"^moxa"),
    ("Pilz", r"^pilz"),
    ("Bosch Rexroth", r"rexroth"),
    ("B&R", r"^b&r|bernecker"),
    ("Omron", r"^omron"),
    ("Mitsubishi", r"^mitsubishi electric"),
    ("Festo", r"^festo"),
    ("SEW", r"^sew"),
    ("Turck", r"turck"),
    ("Murrelektronik", r"^murr"),
    ("ifm", r"^ifm "),
    ("SICK", r"^sick "),
    ("Lenze", r"^lenze"),
    ("Danfoss", r"^danfoss"),
    ("Yaskawa", r"^yaskawa"),
    ("VIPA", r"^vipa"),
    ("Weidmüller", r"^weidm"),
    ("Pepperl+Fuchs", r"^pepperl"),
    ("Endress+Hauser", r"^endress"),
    ("HMS", r"^hms industrial"),
    ("Hilscher", r"^hilscher"),
    ("Advantech", r"^advantech"),
    ("Westermo", r"^westermo"),
    ("Red Lion", r"^red lion"),
    ("Emerson", r"^emerson|^fisher-rosemount|^fisher controls"),
    ("Honeywell", r"^honeywell"),
    ("Yokogawa", r"^yokogawa"),
    ("Keyence", r"^keyence"),
    ("Fanuc", r"^fanuc"),
    ("KUKA", r"^kuka"),
    ("Eaton", r"^eaton|^moeller"),
    ("Rittal", r"^rittal"),
    ("Helmholz", r"^helmholz"),
    ("Cisco", r"^cisco sys"),
    ("HPE", r"^hewlett packard ent|^aruba"),
    ("Axis", r"^axis comm"),
    ("Hikvision", r"hikvision"),
    ("Raspberry Pi", r"^raspberry"),
]

rows = {}
for line in open(sys.argv[1] if len(sys.argv) > 1 else "/usr/share/ieee-data/oui.txt", errors="replace"):
    m = re.match(r"([0-9A-F]{6})\s+\(base 16\)\s+(.*)", line)
    if not m:
        continue
    for i, (_, pattern) in enumerate(MAKERS):
        if re.search(pattern, m[2].strip().lower()):
            rows[int(m[1], 16)] = i
            break
out = ("// Makers of the hardware addresses seen in automation, from the public IEEE list. Made by tools/make_makers.py.\n"
       "static const char* const kMakers[] = {" + ", ".join('"%s"' % n for n, _ in MAKERS) + "};\n"
       "static const struct { uint32_t prefix; uint8_t maker; } kPrefixes[] = {\n")
items = sorted(rows.items())
for i in range(0, len(items), 10):
    out += "  " + " ".join("{0x%06X, %d}," % x for x in items[i:i + 10]) + "\n"
path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "box", "makers.inc")
open(path, "w").write(out + "};\n")
print(len(rows), "prefixes")
