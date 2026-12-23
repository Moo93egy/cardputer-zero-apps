#!/usr/bin/env python3
"""Draws the CardPing icon. 8-bit RGBA PNGs (a 16-bit PNG crash-loops APPLaunch). Usage: tools/make_icon.py"""
import os
from PIL import Image, ImageDraw

out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "images")
S = 1024
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(img)
d.rounded_rectangle((0, 0, S - 1, S - 1), 200, fill=(12, 14, 20, 255), outline=(123, 125, 123, 255), width=20)
for y in range(90, 940, 130):
    d.rectangle((500, y, 524, y + 70), fill=(123, 125, 123, 255))
d.rectangle((150, 420, 230, 780), fill="white")
d.rectangle((794, 210, 874, 570), fill="white")
for i in range(4):  # the ball's trail
    r, x, y = 34 + 8 * i, 330 + 82 * i, 590 - 52 * i
    d.ellipse((x - r, y - r, x + r, y + r), fill=(248, 0, 0, 70 + 45 * i))
d.ellipse((590, 296, 730, 436), fill="white")
for name, size in (("cardping.png", 100), ("cardping-256.png", 256)):
    img.resize((size, size), Image.LANCZOS).save(os.path.join(out, name))
