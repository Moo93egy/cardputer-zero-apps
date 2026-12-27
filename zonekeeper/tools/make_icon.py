#!/usr/bin/env python3
"""Draws the ZoneKeeper icon: one name server and the machines below it, as a tree. 8-bit RGBA PNGs (a 16-bit PNG
crash-loops APPLaunch). Usage: tools/make_icon.py"""
import os
from PIL import Image, ImageDraw

here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "images")
os.makedirs(here, exist_ok=True)
S = 1024
top, bottom = (0x9D, 0x8C, 0xFF), (0x43, 0x2F, 0xA8)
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
dark, light, green = (0x1B, 0x14, 0x45, 255), (0xF7, 0xF5, 0xFF, 255), (0x3F, 0xD9, 0x6B, 255)
W = 44
xs = (222, 512, 802)
d.line([(512, 440), (512, 720)], fill=light, width=W)
d.line([(xs[0], 588), (xs[2], 588)], fill=light, width=W)
for x in (xs[0], xs[2]):
    d.line([(x, 588 - W // 2 + 1), (x, 720)], fill=light, width=W)
d.rounded_rectangle([232, 160, 792, 450], radius=64, fill=light)
d.rounded_rectangle([282, 210, 742, 400], radius=30, fill=dark)
d.ellipse([326, 265, 406, 345], fill=green)
for y in (262, 322):
    d.rounded_rectangle([460, y, 690, y + 28], radius=14, fill=light)
for x in xs:
    d.rounded_rectangle([x - 104, 700, x + 104, 868], radius=44, fill=light)
    d.rounded_rectangle([x - 62, 742, x + 62, 826], radius=18, fill=dark)
for size, name in [(256, "zonekeeper-256.png"), (100, "zonekeeper.png")]:
    out = img.resize((size, size), Image.LANCZOS)
    out.save(os.path.join(here, name), bits=8)
    print(name, out.mode, out.size)
