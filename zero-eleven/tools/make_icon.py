#!/usr/bin/env python3
"""Draws the Zero Eleven icon. 8-bit RGBA PNGs (a 16-bit PNG crash-loops APPLaunch). Usage: tools/make_icon.py"""
import math
import os
from PIL import Image, ImageDraw

out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "images")
S = 1024
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
grass = Image.new("RGBA", (S, S), (76, 156, 62, 255))
d = ImageDraw.Draw(grass)
for k in range(0, 6, 2):  # mown stripes, seen in perspective
    d.polygon([(S * (.2 + k * .1), 0), (S * (.3 + k * .1), 0), (S * (-.5 + (k + 1) * .34), S), (S * (-.5 + k * .34), S)], fill=(92, 178, 74, 255))
d.line([(0, 250), (S, 250)], fill=(240, 246, 236, 255), width=22)
d.ellipse((300, 700, 900, 900), fill=(30, 74, 28, 255))  # the ball's shadow
for i in range(9):  # its flight
    r, x, y = 60 + 20 * i, 60 + 46 * i, 960 - 52 * i
    d.ellipse((x - r, y - r, x + r, y + r), fill=(76 + 12 * i, 156 + 8 * i, 62 + 12 * i, 255))
cx, cy, R = 570, 460, 300
d.ellipse((cx - R - 16, cy - R - 16, cx + R + 16, cy + R + 16), fill=(24, 28, 40, 255))
d.ellipse((cx - R, cy - R, cx + R, cy + R), fill=(250, 250, 250, 255))
ball = Image.new("RGBA", (S, S), (0, 0, 0, 0))
b = ImageDraw.Draw(ball)


def pentagon(x, y, r, turn):
    return [(x + r * math.sin(turn + a * math.tau / 5), y - r * math.cos(turn + a * math.tau / 5)) for a in range(5)]


dark = (24, 28, 40, 255)
inner = pentagon(cx, cy, 105, 0)
b.polygon(inner, fill=dark)
for a in range(5):
    t = a * math.tau / 5
    x, y = cx + 292 * math.sin(t), cy - 292 * math.cos(t)
    b.polygon(pentagon(x, y, 112, t + math.pi), fill=dark)
    b.line([inner[a], (cx + 200 * math.sin(t), cy - 200 * math.cos(t))], fill=dark, width=16)
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).ellipse((cx - R, cy - R, cx + R, cy + R), fill=255)
grass.paste(ball, (0, 0), Image.composite(ball.getchannel("A"), Image.new("L", (S, S), 0), mask))
corner = Image.new("L", (S, S), 0)
ImageDraw.Draw(corner).rounded_rectangle((0, 0, S - 1, S - 1), 200, fill=255)
img.paste(grass, (0, 0), corner)
for name, size in (("zeroeleven.png", 100), ("zeroeleven-256.png", 256)):
    img.resize((size, size), Image.LANCZOS).save(os.path.join(out, name))
