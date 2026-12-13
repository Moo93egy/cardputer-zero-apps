#!/usr/bin/env python3
"""Draws the LabDash icon (a 2x3 grid of status tiles) into assets/images."""
import os
from PIL import Image, ImageDraw

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "images")
S = 1024
im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(im)
d.rounded_rectangle([0, 0, S - 1, S - 1], radius=220, fill=(13, 17, 23, 255))
colors = [(63, 185, 80), (63, 185, 80), (210, 153, 34), (63, 185, 80), (248, 81, 73), (63, 185, 80)]
pad, gap = 120, 44
tw = (S - 2 * pad - gap) // 2
th = (S - 2 * pad - 2 * gap) // 3
for i, c in enumerate(colors):
    x = pad + (i % 2) * (tw + gap)
    y = pad + (i // 2) * (th + gap)
    d.rounded_rectangle([x, y, x + tw, y + th], radius=40, fill=(31, 41, 55, 255))
    d.rounded_rectangle([x, y, x + 34, y + th], radius=17, fill=c + (255,))
    # a "value" bar and a "caption" bar
    d.rounded_rectangle([x + 70, y + 50, x + tw - 60, y + 50 + 54], radius=27, fill=(230, 237, 243, 255))
    d.rounded_rectangle([x + 70, y + th - 70, x + tw - 120, y + th - 44], radius=13, fill=(139, 148, 158, 255))
os.makedirs(OUT, exist_ok=True)
for size, name in [(512, "labdash-512.png"), (256, "labdash-256.png"), (100, "labdash.png"), (80, "labdash_80.png")]:
    im.resize((size, size), Image.LANCZOS).save(os.path.join(OUT, name))
print("icons written")
