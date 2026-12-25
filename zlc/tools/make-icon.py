#!/usr/bin/env python3
"""Draws the app icon (own artwork): a Z whose slanted stroke is a play button. Usage: tools/make-icon.py"""
import os
from PIL import Image, ImageDraw

S = 1024
top, bottom = (255, 150, 40), (214, 74, 8)
grad = Image.new("RGB", (1, S))
for y in range(S):
    grad.putpixel((0, y), tuple(round(a + (b - a) * y / S) for a, b in zip(top, bottom)))
grad = grad.resize((S, S))
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle((24, 24, S - 24, S - 24), 210, fill=255)
icon = Image.new("RGBA", (S, S), (0, 0, 0, 0))
icon.paste(grad, (0, 0), mask)
d = ImageDraw.Draw(icon)
white, dark = (255, 255, 255, 255), (38, 30, 30, 255)
# The two bars of the Z with round ends, and its slanted stroke.
for y in (232, 792):
    d.line((262, y, 762, y), fill=white, width=124)
    for x in (262, 762):
        d.ellipse((x - 62, y - 62, x + 62, y + 62), fill=white)
d.polygon([(690, 232), (824, 232), (334, 792), (200, 792)], fill=white)
# The play triangle, with a rim so it stands off the Z.
tri = [(436, 348), (436, 676), (720, 512)]
d.line(tri + tri[:2], fill=(233, 108, 22, 255), width=96, joint="curve")
d.polygon(tri, fill=dark)
d.line(tri + tri[:2], fill=dark, width=36, joint="curve")

out = os.path.join(os.path.dirname(__file__), "..", "assets", "images")
os.makedirs(out, exist_ok=True)
# 8 bits per channel: the launcher crashes on 16-bit PNGs.
icon.resize((256, 256), Image.LANCZOS).save(os.path.join(out, "zlc-256.png"))
icon.resize((100, 100), Image.LANCZOS).save(os.path.join(out, "zlc.png"))
