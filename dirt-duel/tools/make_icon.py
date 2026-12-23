#!/usr/bin/env python3
"""Draws the Dirt Duel icon. 8-bit RGBA PNGs (a 16-bit PNG crash-loops APPLaunch). Usage: tools/make_icon.py"""
import math
import os
from PIL import Image, ImageDraw

out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "images")
S = 1024
INK = (16, 18, 34, 255)
img = Image.new("RGBA", (S, S))
d = ImageDraw.Draw(img)
stops = [(0, (38, 30, 88)), (0.5, (150, 66, 128)), (0.85, (255, 170, 110)), (1, (255, 190, 130))]
for y in range(S):
    t = y / 760
    for (a, ca), (b, cb) in zip(stops, stops[1:]):
        if t <= b or b == 1:
            f = min((t - a) / (b - a), 1)
            d.line((0, y, S, y), fill=tuple(int(p + (q - p) * f) for p, q in zip(ca, cb)) + (255,))
            break
d.ellipse((640, 150, 850, 360), fill=(255, 222, 150, 255))


def ground(x, drop=0):
    return 700 + 60 * math.sin(x / 210 + 0.6) + drop


d.polygon([(0, S)] + [(x, 610 + 60 * math.sin(x / 130)) for x in range(0, S + 8, 8)] + [(S, S)], fill=(84, 42, 102, 255))
for drop, color in ((0, (142, 214, 92)), (34, (74, 152, 74)), (64, (150, 92, 58)), (170, (124, 72, 50)), (260, (98, 55, 44))):
    d.polygon([(0, S)] + [(x, ground(x, drop)) for x in range(0, S + 8, 8)] + [(S, S)], fill=color + (255,))
# The shot
for i in range(6):
    t, r = i / 5, 13 + 3 * i
    x, y = 560 + 250 * t, 330 + 10 * t - 330 * t * (1 - t) * 0.7
    d.ellipse((x - r, y - r, x + r, y + r), fill=(255, 244, 214, 130 + 25 * i))
# The tank
x, y = 370, ground(370) - 4
d.line((x + 10, y - 200, x + 165, y - 345), fill=INK, width=92)
d.line((x + 10, y - 200, x + 158, y - 338), fill=(255, 196, 150, 255), width=52)
d.rounded_rectangle((x - 250, y - 135, x + 250, y + 22), 72, fill=INK)
for k in (-165, -55, 55, 165):
    d.ellipse((x + k - 44, y - 100, x + k + 44, y - 12), fill=(120, 126, 150, 255))
d.ellipse((x - 122, y - 322, x + 122, y - 78), fill=INK)
d.polygon([(x - 160, y - 215), (x + 160, y - 215), (x + 235, y - 112), (x - 235, y - 112)], fill=(255, 138, 61, 255), outline=INK, width=14)
d.ellipse((x - 100, y - 300, x + 100, y - 100), fill=(255, 138, 61, 255))
d.ellipse((x - 62, y - 270, x - 8, y - 216), fill=(255, 214, 180, 255))
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle((0, 0, S - 1, S - 1), 200, fill=255)
img.putalpha(mask)
for name, size in (("dirt-duel.png", 100), ("dirt-duel-256.png", 256)):
    img.resize((size, size), Image.LANCZOS).save(os.path.join(out, name))
