#!/usr/bin/env python3
"""Draws the Beyond Earth icon: the game's title planet with Mars and a rocket trail. Own drawing.
8-bit RGBA PNGs (a 16-bit PNG crash-loops APPLaunch). Usage: tools/make_icon.py"""
import os
from PIL import Image, ImageDraw

here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "images")
P = 64  # drawn as pixel art, like the game
img = Image.new("RGBA", (P, P), (0, 0, 0, 0))
d = ImageDraw.Draw(img)
d.rounded_rectangle([0, 0, P - 1, P - 1], radius=13, fill="#0b1020")
for x, y, c in [(8, 14, "#ffffff"), (18, 7, "#7d8597"), (34, 10, "#ffffff"), (57, 33, "#7d8597"), (30, 20, "#7d8597"),
                (55, 50, "#ffffff"), (7, 31, "#7d8597"), (44, 27, "#7cc7ff")]:
    d.point((x, y), c)
cx, cy, r = 24, 42, 17                      # Earth
for y in range(cy - r, cy + r + 1):
    for x in range(cx - r, cx + r + 1):
        q = (x - cx) ** 2 + (y - cy) ** 2
        if q <= r * r:
            shade = (x - cx) + (y - cy) > 9
            land = (x - 17) ** 2 / 60 + (y - 36) ** 2 / 26 < 1 or (x - 30) ** 2 / 34 + (y - 47) ** 2 / 18 < 1 or (y < cy - 14)
            img.putpixel((x, y), tuple(bytes.fromhex(("4f7a40" if shade else "6a994e") if land else ("17486b" if shade else "1f6f9f"))) + (255,))
d.ellipse([46, 7, 56, 17], fill="#d0583c")  # Mars
d.rectangle([49, 10, 51, 11], fill="#a83c22")
trail = [(33, 29), (35, 27), (37, 25), (38, 23), (40, 21)]
for i, (x, y) in enumerate(trail):
    d.rectangle([x, y, x + 1, y + 1], fill=["#5a6a90", "#7d8597", "#b9c0cc", "#ff8a40", "#f2c14e"][i])
d.polygon([(41, 20), (43, 22), (47, 18), (47, 15), (44, 15)], fill="#f4f4f4")
d.point((45, 17), "#7cc7ff")
big = img.resize((256, 256), Image.NEAREST)
big.save(os.path.join(here, "beyond-earth-256.png"))
big.resize((100, 100), Image.LANCZOS).save(os.path.join(here, "beyond-earth.png"))
