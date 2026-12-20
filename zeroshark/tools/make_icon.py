#!/usr/bin/env python3
"""Draws the ZeroShark icon: a white shark fin cutting through packet waves, on Wireshark-like blue.
Own drawing, not the Wireshark logo. 8-bit RGBA PNGs (a 16-bit PNG crash-loops APPLaunch).
Usage: tools/make_icon.py"""
import math
import os
from PIL import Image, ImageDraw

here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "images")
S = 1024
W = (255, 255, 255, 255)


def bez(p0, p1, p2, p3, n=60):
    out = []
    for i in range(n + 1):
        t = i / n
        u = 1 - t
        out.append(tuple(u**3 * a + 3 * u * u * t * b + 3 * u * t * t * c + t**3 * d
                         for a, b, c, d in zip(p0, p1, p2, p3)))
    return out


img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
grad = Image.new("RGBA", (S, S))
top, bottom = (0x1F, 0x8F, 0xC6), (0x0B, 0x4C, 0x74)
gd = ImageDraw.Draw(grad)
for y in range(S):
    t = y / (S - 1)
    gd.line([(0, y), (S, y)], fill=tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,))
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle([0, 0, S - 1, S - 1], radius=220, fill=255)
img.paste(grad, (0, 0), mask)
d = ImageDraw.Draw(img)

# Fin: swept-back curved leading edge, hooked tip, concave trailing edge.
base_y = 610
fin = (bez((290, base_y + 20), (330, 420), (480, 220), (730, 160))
       + bez((730, 160), (600, 260), (590, 450), (700, base_y + 20))[1:])
d.polygon(fin, fill=W)

# Waves under the fin: a flowing line, then packet rows that thin out.
xs = range(150, 875, 2)
mid = [(x, base_y + 18 * math.sin((x - 150) / 725 * 2 * math.pi * 1.5)) for x in xs]
d.polygon([(x, y - 20) for x, y in mid] + [(x, y + 20) for x, y in reversed(mid)], fill=W)
for x, y in (mid[0], mid[-1]):
    d.ellipse([x - 20, y - 20, x + 20, y + 20], fill=W)
for i, (x0, x1, h) in enumerate([(190, 834, 36), (250, 774, 30), (320, 704, 24)]):
    y = 720 + i * 72
    d.rounded_rectangle([x0, y, x1, y + h], radius=h // 2, fill=(255, 255, 255, 230 - i * 55))

for size, name in [(256, "zeroshark-256.png"), (100, "zeroshark.png")]:
    out = img.resize((size, size), Image.LANCZOS)
    out.save(os.path.join(here, name), bits=8)
    print(name, out.mode, out.size)
