#!/usr/bin/env python3
"""Draws the SiteBox icon: a site case with a network socket and four service lights. 8-bit RGBA PNGs (a 16-bit PNG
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
# the case and its handle
d.rounded_rectangle([362, 170, 662, 380], radius=70, outline=light, width=52)
d.rounded_rectangle([150, 290, 874, 850], radius=80, fill=light)
# the network socket
d.rounded_rectangle([352, 380, 672, 640], radius=30, fill=dark)
d.rectangle([432, 640, 592, 690], fill=dark)
for i in range(6):
    x = 392 + i * 44
    d.rectangle([x, 380, x + 20, 460], fill=(0xF0, 0xC0, 0x40, 255))
# four services
for i, c in enumerate([(0x3F, 0xB9, 0x50, 255)] * 3 + [(0xF0, 0xA0, 0x30, 255)]):
    x = 302 + i * 140
    d.ellipse([x - 34, 734, x + 34, 802], fill=c)
for size, name in [(256, "sitebox-256.png"), (100, "sitebox.png")]:
    out = img.resize((size, size), Image.LANCZOS)
    out.save(os.path.join(here, name), bits=8)
    print(name, out.mode, out.size)
