#!/usr/bin/env python3
"""Draws the PacketZero icon: a coloured packet list under a signal trace, on a blue gradient.
8-bit RGBA PNGs (a 16-bit PNG crash-loops APPLaunch). Usage: tools/make_icon.py"""
import os
from PIL import Image, ImageDraw

here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "images")
S = 1024
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
grad = Image.new("RGBA", (S, S))
top, bottom = (0x2B, 0x9A, 0xD6), (0x0E, 0x4F, 0x78)
gd = ImageDraw.Draw(grad)
for y in range(S):
    t = y / (S - 1)
    gd.line([(0, y), (S, y)], fill=tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,))
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle([0, 0, S - 1, S - 1], radius=220, fill=255)
img.paste(grad, (0, 0), mask)
d = ImageDraw.Draw(img)
# Signal trace.
pts = [(150, 300), (330, 300), (390, 170), (470, 420), (540, 230), (600, 300), (874, 300)]
d.line(pts, fill=(255, 255, 255, 255), width=44, joint="curve")
for p in (pts[0], pts[-1]):
    d.ellipse([p[0] - 22, p[1] - 22, p[0] + 22, p[1] + 22], fill=(255, 255, 255, 255))
# Packet list rows in the packet-list colours (TCP, UDP, HTTP, ARP, selected).
rows = [(0xE7, 0xE6, 0xFF), (0xDA, 0xEE, 0xFF), (0x38, 0x75, 0xD7), (0xE4, 0xFF, 0xC7), (0xFA, 0xF0, 0xD7)]
x0, x1 = 150, 874
for i, c in enumerate(rows):
    y0 = 470 + i * 95
    d.rounded_rectangle([x0, y0, x1, y0 + 72], radius=18, fill=c + (255,))
    ink = (255, 255, 255, 255) if i == 2 else (0x12, 0x27, 0x2E, 255)
    d.rounded_rectangle([x0 + 36, y0 + 26, x0 + 110, y0 + 46], radius=8, fill=ink)
    d.rounded_rectangle([x0 + 150, y0 + 26, x0 + 300 + (i * 53) % 220, y0 + 46], radius=8, fill=ink)
for size, name in [(256, "packetzero-256.png"), (100, "packetzero.png")]:
    out = img.resize((size, size), Image.LANCZOS)
    out.save(os.path.join(here, name), bits=8)
    print(name, out.mode, out.size)
