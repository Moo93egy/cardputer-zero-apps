#!/usr/bin/env python3
"""Draws the ZeroRouter icon: a router with three network sockets, one lit as the way out. 8-bit RGBA PNGs (a 16-bit PNG
crash-loops APPLaunch). Usage: tools/make_icon.py"""
import os
from PIL import Image, ImageDraw

here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "images")
os.makedirs(here, exist_ok=True)
S = 1024
top, bottom = (0x3C, 0xC4, 0xDC), (0x0F, 0x55, 0x68)
grad = Image.new("RGBA", (S, S))
gd = ImageDraw.Draw(grad)
for y in range(S):
    t = y / (S - 1)
    gd.line([(0, y), (S, y)], fill=tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,))
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle([0, 0, S - 1, S - 1], radius=220, fill=255)
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
img.paste(grad, (0, 0), mask)
d = ImageDraw.Draw(img)
dark, light = (0x0B, 0x2C, 0x36, 255), (0xF3, 0xFB, 0xFD, 255)
# one way out, two ways in
line = 46
d.line([(512, 470), (512, 250)], fill=light, width=line)
d.polygon([(512, 130), (402, 290), (622, 290)], fill=light)
d.line([(272, 470), (272, 372), (512, 372)], fill=light, width=line, joint="curve")
d.line([(752, 470), (752, 372), (512, 372)], fill=light, width=line, joint="curve")
# the router
d.rounded_rectangle([110, 450, 914, 850], radius=80, fill=light)
# its sockets
for i in range(3):
    x = 180 + i * 236
    d.rounded_rectangle([x, 520, x + 192, 680], radius=22, fill=dark)
    d.rectangle([x + 50, 680, x + 142, 716], fill=dark)
    for k in range(4):
        d.rectangle([x + 36 + k * 34, 520, x + 52 + k * 34, 575], fill=(0xF0, 0xC0, 0x40, 255))
    d.ellipse([x + 68, 748, x + 124, 804], fill=(0xF0, 0xA0, 0x30, 255) if i == 1 else (0x3F, 0xB9, 0x50, 255))
for size, name in [(256, "zerorouter-256.png"), (100, "zerorouter.png")]:
    out = img.resize((size, size), Image.LANCZOS)
    out.save(os.path.join(here, name), bits=8)
    print(name, out.mode, out.size)
