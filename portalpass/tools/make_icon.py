#!/usr/bin/env python3
"""Draws the PortalPass icon: Wi-Fi arcs in an open doorway. 8-bit RGBA PNGs (a 16-bit PNG crash-loops
APPLaunch). Usage: tools/make_icon.py"""
import os
from PIL import Image, ImageDraw

here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "images")
S = 1024
top, bottom = (0x2D, 0xD4, 0xBF), (0x0F, 0x76, 0x6E)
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
dark, light = (0x0B, 0x1F, 0x22, 255), (0xF4, 0xFF, 0xFD, 255)
d.rounded_rectangle([222, 130, 802, 1000], radius=50, fill=light)  # the door frame
d.rectangle([272, 180, 752, 1000], fill=dark)
d.rectangle([140, 870, 884, 914], fill=light)                      # the threshold
d.rectangle([0, 914, S, S], fill=(0, 0, 0, 0))
floor = Image.new("RGBA", (S, S), (0, 0, 0, 0))
floor.paste(grad, (0, 0), mask)
img.paste(floor.crop((0, 914, S, S)), (0, 914))
cx, cy = 512, 680
for r in (310, 210, 112):
    d.arc([cx - r, cy - r, cx + r, cy + r], 225, 315, fill=light, width=58)
d.ellipse([cx - 44, cy - 44, cx + 44, cy + 44], fill=(0x2D, 0xD4, 0xBF, 255))
for size, name in [(256, "portalpass-256.png"), (100, "portalpass.png")]:
    out = img.resize((size, size), Image.LANCZOS)
    out.save(os.path.join(here, name), bits=8)
    print(name, out.mode, out.size)
