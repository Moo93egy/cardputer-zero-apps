#!/usr/bin/env python3
"""Draws the Zutty icon: a terminal whose Z is a lightning bolt.
8-bit RGBA PNGs (a 16-bit PNG crash-loops APPLaunch). Usage: tools/make_icon.py"""
import os
from PIL import Image, ImageDraw

here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "images")
S = 1024
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
grad = Image.new("RGBA", (S, S))
top, bottom = (0x3F, 0x86, 0xF0), (0x12, 0x35, 0x86)
gd = ImageDraw.Draw(grad)
for y in range(S):
    t = y / (S - 1)
    gd.line([(0, y), (S, y)], fill=tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,))
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle([0, 0, S - 1, S - 1], radius=220, fill=255)
img.paste(grad, (0, 0), mask)
d = ImageDraw.Draw(img)
CASE, SCREEN, YELLOW, GREEN = (0xE6, 0xEC, 0xF5, 255), (0x08, 0x10, 0x18, 255), (0xFF, 0xC8, 0x3D, 255), (0x5F, 0xD3, 0x8D, 255)
d.rounded_rectangle([130, 160, 894, 760], radius=80, fill=CASE)
d.rounded_rectangle([180, 210, 844, 710], radius=46, fill=SCREEN)
d.rectangle([440, 760, 584, 830], fill=CASE)
d.rounded_rectangle([300, 820, 724, 884], radius=32, fill=CASE)
d.line([(236, 290), (306, 350), (236, 410)], fill=GREEN, width=38, joint="curve")
d.polygon([(404, 270), (764, 270), (764, 346), (600, 446), (742, 446), (404, 672), (506, 500), (398, 500), (586, 356), (404, 356)], fill=YELLOW)
os.makedirs(here, exist_ok=True)
for size, name in [(256, "zutty-zero-256.png"), (100, "zutty-zero.png")]:
    out = img.resize((size, size), Image.LANCZOS)
    out.save(os.path.join(here, name))
    print(name, out.mode, out.size)
