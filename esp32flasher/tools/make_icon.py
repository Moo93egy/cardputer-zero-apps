#!/usr/bin/env python3
"""Draws the ESP32Flasher icon: a chip with a lightning bolt.
8-bit RGBA PNGs (a 16-bit PNG crash-loops APPLaunch). Usage: tools/make_icon.py"""
import os
from PIL import Image, ImageDraw

here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "images")
S = 1024
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
grad = Image.new("RGBA", (S, S))
top, bottom = (0xFF, 0x9A, 0x45), (0xB8, 0x3A, 0x0C)
gd = ImageDraw.Draw(grad)
for y in range(S):
    t = y / (S - 1)
    gd.line([(0, y), (S, y)], fill=tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,))
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle([0, 0, S - 1, S - 1], radius=220, fill=255)
img.paste(grad, (0, 0), mask)
d = ImageDraw.Draw(img)
PIN, BODY, EDGE, BOLT = (0xFF, 0xE9, 0xD6, 255), (0x26, 0x20, 0x2C, 255), (0x4A, 0x40, 0x55, 255), (0xFF, 0xD2, 0x4A, 255)
for i in range(5):  # the pins on all four sides
    p = 300 + i * 94
    for box in ([p, 140, p + 48, 884], [140, p, 884, p + 48]):
        d.rounded_rectangle(box, radius=16, fill=PIN)
d.rounded_rectangle([222, 222, 802, 802], radius=70, fill=BODY, outline=EDGE, width=14)
d.ellipse([276, 276, 324, 324], fill=EDGE)
d.polygon([(572, 290), (376, 556), (500, 556), (452, 736), (652, 466), (526, 466)], fill=BOLT)
os.makedirs(here, exist_ok=True)
for size, name in [(256, "esp32flasher-256.png"), (100, "esp32flasher.png")]:
    out = img.resize((size, size), Image.LANCZOS)
    out.save(os.path.join(here, name), bits=8)
    print(name, out.mode, out.size)
