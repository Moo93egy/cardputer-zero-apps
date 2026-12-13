#!/usr/bin/env python3
"""Draws the ProxZero icon: three server units on the rust-to-amber gradient. 8-bit RGBA PNGs
(a 16-bit PNG crash-loops APPLaunch). Usage: tools/make_icon.py"""
import os
from PIL import Image, ImageDraw

here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "images")
S = 1024
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
grad = Image.new("RGBA", (S, S))
top, bottom = (0xF5, 0xA6, 0x23), (0xD9, 0x48, 0x0F)
gd = ImageDraw.Draw(grad)
for y in range(S):
    t = y / (S - 1)
    gd.line([(0, y), (S, y)], fill=tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,))
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle([0, 0, S - 1, S - 1], radius=220, fill=255)
img.paste(grad, (0, 0), mask)
d = ImageDraw.Draw(img)
dark = (0x16, 0x1B, 0x22, 255)
leds = [(0x3F, 0xB9, 0x50, 255), (0x3F, 0xB9, 0x50, 255), (0xF5, 0xA6, 0x23, 255)]
x0, x1 = 190, 834
for i in range(3):
    y0 = 215 + i * 210
    d.rounded_rectangle([x0, y0, x1, y0 + 170], radius=40, fill=dark)
    d.ellipse([x0 + 60, y0 + 55, x0 + 120, y0 + 115], fill=leds[i])
    for k in range(4):  # drive bays
        bx = x0 + 300 + k * 75
        d.rounded_rectangle([bx, y0 + 50, bx + 45, y0 + 120], radius=10, fill=(0x2A, 0x32, 0x3D, 255))
for size, name in [(256, "proxzero-256.png"), (100, "proxzero.png")]:
    out = img.resize((size, size), Image.LANCZOS)
    out.save(os.path.join(here, name), bits=8)
    print(name, out.mode, out.size)
