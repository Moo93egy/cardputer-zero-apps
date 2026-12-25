#!/usr/bin/env python3
"""Turns the PPM screenshots into PNGs (2x) and one contact sheet. Usage: montage.py <dir>"""
import sys, glob, os
from PIL import Image
d = sys.argv[1]
files = sorted(glob.glob(os.path.join(d, "*.ppm")))
imgs = []
for f in files:
    im = Image.open(f).convert("RGB")
    im.save(f[:-4] + ".png")
    imgs.append(im.resize((640, 340), Image.NEAREST))
cols = 3
rows = (len(imgs) + cols - 1) // cols
sheet = Image.new("RGB", (cols * 650, rows * 350), (40, 40, 40))
for i, im in enumerate(imgs):
    sheet.paste(im, ((i % cols) * 650 + 5, (i // cols) * 350 + 5))
sheet.save(os.path.join(d, "sheet.png"))
print(len(imgs), "screens")
