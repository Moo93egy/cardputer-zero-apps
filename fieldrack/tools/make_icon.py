#!/usr/bin/env python3
"""Draws the FieldRack icon: three I/O modules on a rail, one of them wired to the field.
8-bit RGBA PNGs (a 16-bit PNG crash-loops APPLaunch). Usage: tools/make_icon.py"""
import os
from PIL import Image, ImageDraw

here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "images")
S = 1024
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
grad = Image.new("RGBA", (S, S))
top, bottom = (0x1E, 0xA8, 0x9A), (0x0B, 0x4A, 0x52)
gd = ImageDraw.Draw(grad)
for y in range(S):
    t = y / (S - 1)
    gd.line([(0, y), (S, y)], fill=tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,))
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle([0, 0, S - 1, S - 1], radius=220, fill=255)
img.paste(grad, (0, 0), mask)
d = ImageDraw.Draw(img)

WHITE, DARK = (0xF4, 0xF8, 0xF9, 255), (0x1B, 0x26, 0x2D, 255)
GREEN, AMBER, OFF = (0x4C, 0xD0, 0x7D, 255), (0xFF, 0xB5, 0x2E, 255), (0x5C, 0x6B, 0x76, 255)
d.rectangle([90, 330, 934, 400], fill=(0xB9, 0xC9, 0xCE, 255))  # the rail
lamps = [(GREEN, GREEN, OFF), (GREEN, OFF, GREEN), (AMBER, GREEN, OFF)]
for m in range(3):
    x = 165 + m * 238
    d.rounded_rectangle([x, 180, x + 218, 660], radius=30, fill=WHITE)
    d.rounded_rectangle([x + 34, 222, x + 184, 424], radius=18, fill=DARK)
    for i, c in enumerate(lamps[m]):
        y = 256 + i * 67
        d.ellipse([x + 56, y - 18, x + 92, y + 18], fill=c)
        d.rounded_rectangle([x + 108, y - 9, x + 164, y + 9], radius=9, fill=OFF)
    if m == 1:  # the network socket
        d.rounded_rectangle([x + 44, 490, x + 174, 610], radius=12, fill=DARK)
    else:
        for i in range(2):
            for k in range(2):
                d.rounded_rectangle([x + 46 + k * 74, 486 + i * 74, x + 98 + k * 74, 538 + i * 74], radius=10, fill=DARK)
# the cable: out of the socket and away
cx = 165 + 238 + 109
d.rounded_rectangle([cx - 44, 520, cx + 44, 690], radius=14, fill=AMBER)
d.rectangle([cx - 17, 690, cx + 17, 790], fill=AMBER)
d.arc([cx - 17, 690, cx + 183, 857], 90, 180, fill=AMBER, width=34)
d.rectangle([cx + 80, 823, 900, 857], fill=AMBER)

for size, name in [(256, "fieldrack-256.png"), (100, "fieldrack.png")]:
    out = img.resize((size, size), Image.LANCZOS)
    out.save(os.path.join(here, name), bits=8)
    print(name, out.mode, out.size)
