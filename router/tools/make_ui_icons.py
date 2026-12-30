#!/usr/bin/env python3
"""Draws the app's own small icons (one colour, 8-bit coverage) into src/ui/icons.inc and icons_list.inc. Usage: tools/make_ui_icons.py [preview.png]"""
import os
import sys
from PIL import Image, ImageDraw

SIZES = (28, 24, 16)
K = 24  # pixels per unit; an icon is 24 x 24 units


class Pen:
    def __init__(self, bold):
        self.im = Image.new("L", (24 * K, 24 * K), 0)
        self.d = ImageDraw.Draw(self.im)
        self.w = bold

    def line(self, *p, w=None, fill=255):
        w = w or self.w
        q = [(x * K, y * K) for x, y in p]
        self.d.line(q, fill=fill, width=int(w * K), joint="curve")
        for x, y in (q[0], q[-1]):
            r = w * K / 2
            self.d.ellipse([x - r, y - r, x + r, y + r], fill=fill)

    def ring(self, x, y, r, w=None):
        w = w or self.w
        self.d.ellipse([(x - r - w / 2) * K, (y - r - w / 2) * K, (x + r + w / 2) * K, (y + r + w / 2) * K], outline=255, width=int(w * K))

    def dot(self, x, y, r, fill=255):
        self.d.ellipse([(x - r) * K, (y - r) * K, (x + r) * K, (y + r) * K], fill=fill)

    def box(self, x, y, w, h, r=2, fill=None, line=None):
        h2 = (line or self.w) / 2
        if fill is not None:
            self.d.rounded_rectangle([x * K, y * K, (x + w) * K, (y + h) * K], r * K, fill=fill)
        else:
            self.d.rounded_rectangle([(x - h2) * K, (y - h2) * K, (x + w + h2) * K, (y + h + h2) * K], (r + h2) * K, outline=255, width=int(h2 * 2 * K))

    def arc(self, x, y, r, a, b, w=None):
        w = w or self.w
        self.d.arc([(x - r - w / 2) * K, (y - r - w / 2) * K, (x + r + w / 2) * K, (y + r + w / 2) * K], a, b, fill=255, width=int(w * K))

    def poly(self, *p, fill=255):
        self.d.polygon([(x * K, y * K) for x, y in p], fill=fill)


def globe(p):
    p.ring(12, 12, 9)
    p.d.ellipse([(8 - p.w / 2) * K, (3 - p.w / 2) * K, (16 + p.w / 2) * K, (21 + p.w / 2) * K], outline=255, width=int(p.w * K))
    p.line((3.5, 12), (20.5, 12))


def wifi(p):
    for r in (4.5, 9, 13.5):
        p.arc(12, 19, r, 225, 315, w=p.w * 1.15)
    p.dot(12, 18.6, 1.9)


def cable(p):  # a network plug
    p.box(5, 4, 14, 11, 1.5)
    p.line((9, 4), (9, 8)), p.line((12, 4), (12, 8)), p.line((15, 4), (15, 8))
    p.box(8.5, 15, 7, 3, .5, fill=255)
    p.line((12, 18), (12, 22))


def usb(p):  # an adapter
    p.box(8, 9, 8, 12, 1.5)
    p.box(9.5, 3, 5, 6, .5)
    p.dot(12, 15, 1.7)


def router(p):
    p.box(2.5, 12, 19, 8, 2)
    p.line((7, 12), (5, 4)), p.line((17, 12), (19, 4))
    p.dot(7, 16, 1.3), p.dot(11, 16, 1.3), p.line((15, 16), (18, 16))


def machines(p):
    p.box(4.5, 5, 15, 10, 1.5)
    p.line((2, 19), (22, 19))


def setup(p):  # a wand
    p.line((4, 20), (14, 10), w=p.w * 1.5)
    for x, y, r in ((17.5, 6.5, 3.6), (7, 6, 2.4), (19, 16, 2.4)):
        p.poly((x, y - r), (x + r * .28, y - r * .28), (x + r, y), (x + r * .28, y + r * .28), (x, y + r), (x - r * .28, y + r * .28), (x - r, y), (x - r * .28, y - r * .28))


def traffic(p):
    p.line((3, 3), (3, 21), (21, 21))
    p.line((7, 16), (11, 10), (14.5, 13.5), (20, 6))


def web(p):
    p.box(3, 4.5, 18, 15, 2)
    p.line((3, 9.5), (21, 9.5))
    p.dot(6.2, 7, .9), p.dot(9, 7, .9)


def settings(p):
    for y, x in ((6, 15), (12, 8), (18, 14)):
        p.line((3, y), (21, y))
        p.dot(x, y, 3.1)
        p.dot(x, y, 1.2, fill=0)


def networks(p):
    p.box(8.5, 2.5, 7, 5, 1), p.box(2, 16.5, 7, 5, 1), p.box(15, 16.5, 7, 5, 1)
    p.line((12, 8), (12, 12)), p.line((5.5, 16), (5.5, 12), (18.5, 12), (18.5, 16))


def rules(p):  # a shield
    p.line((12, 2.8), (20, 5.5), (20, 12), (17.5, 17), (12, 21.2), (6.5, 17), (4, 12), (4, 5.5), (12, 2.8))
    p.line((8.5, 11.8), (11.2, 14.5), (15.8, 9))


def routes(p):
    p.ring(5, 19, 2.4), p.ring(19, 5, 2.4)
    p.line((7.5, 19), (15, 19)), p.arc(15, 15.5, 3.5, -90, 90), p.line((15, 12), (9, 12)), p.arc(9, 8.5, 3.5, 90, 270), p.line((9, 5), (16.5, 5))


def events(p):
    for y in (6, 12, 18):
        p.dot(4, y, 1.7), p.line((9, y), (21, y))


def ports(p):
    p.box(2.5, 6, 19, 12, 2)
    for x in (6, 13.2):
        p.box(x, 10, 4.8, 4.6, .6, fill=255)


def off(p):
    p.arc(12, 13, 8, -55, 235), p.line((12, 3), (12, 12))


def warn(p):
    p.line((12, 3), (22, 20.5), (2, 20.5), (12, 3))
    p.line((12, 9.5), (12, 14)), p.dot(12, 17.3, 1.3)


def check(p):
    p.ring(12, 12, 9), p.line((7.5, 12.3), (10.8, 15.5), (16.5, 8.8))


def bolt(p):
    p.poly((13.5, 2), (4.5, 13.5), (11, 13.5), (9.5, 22), (19.5, 9.5), (12.5, 9.5))


def home(p):
    p.line((2.5, 12), (12, 3.5), (21.5, 12)), p.line((5.5, 11), (5.5, 20.5), (18.5, 20.5), (18.5, 11))
    p.box(10, 14, 4, 6.5, .5, fill=255)


ICONS = [globe, wifi, cable, usb, router, machines, setup, traffic, web, settings, networks, rules, routes, events, ports, off, warn, check, bolt, home]

here = os.path.dirname(os.path.abspath(__file__))
sheet = Image.new("L", (len(ICONS) * 32, 100), 20)
with open(os.path.join(here, "..", "src", "ui", "icons.inc"), "w") as f:
    f.write("// Made by tools/make_ui_icons.py. Coverage, one byte for each pixel.\n")
    f.write("constexpr int kIconSizes[] = {%s};\n" % ", ".join(map(str, SIZES)))
    for row, size in enumerate(SIZES):
        f.write("const unsigned char kIcons%d[%d][%d] = {\n" % (size, len(ICONS), size * size))
        for n, draw in enumerate(ICONS):
            p = Pen(2.4 if size == 16 else 1.9)
            draw(p)
            im = p.im.resize((size, size), Image.BOX)
            sheet.paste(im, (n * 32 + 2, 2 + row * 32))
            f.write("{" + ",".join(map(str, im.tobytes())) + "},\n")
        f.write("};\n")
with open(os.path.join(here, "..", "src", "ui", "icons_list.inc"), "w") as f:
    f.write("// Made by tools/make_ui_icons.py\nenum class Icon { None = -1, " + ", ".join(i.__name__.capitalize() for i in ICONS) + " };\n")
if len(sys.argv) > 1:
    sheet.resize((sheet.width * 3, sheet.height * 3), Image.NEAREST).save(sys.argv[1])
