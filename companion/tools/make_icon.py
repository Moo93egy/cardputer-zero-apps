"""Draws the ZeroLink icon: a handheld with keys and a radio wave in the shape of a Z's corner."""
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
GREEN, INK, LIGHT = (32, 228, 124, 255), (8, 10, 11, 255), (245, 246, 242, 255)


def draw(size, rounded=True, scale=1.0):
    s = 1024
    im = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    if rounded:
        d.rounded_rectangle((0, 0, s - 1, s - 1), 220, INK)
    art = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    a = ImageDraw.Draw(art)
    a.rounded_rectangle((170, 420, 854, 850), 70, LIGHT)          # body
    a.rounded_rectangle((222, 472, 610, 660), 28, INK)            # screen
    z = [(290, 516), (420, 516), (420, 540), (340, 596), (420, 596), (420, 620), (290, 620), (290, 596), (370, 540), (290, 540)]
    a.polygon(z, fill=GREEN)
    for r in range(2):                                            # keys
        for c in range(8):
            x, y = 222 + c * 74, 700 + r * 62
            a.rounded_rectangle((x, y, x + 54, y + 42), 12, INK)
    a.rounded_rectangle((650, 472, 802, 660), 28, GREEN)
    for i, r in enumerate((90, 180, 270)):                        # waves
        a.arc((726 - r, 400 - r, 726 + r, 400 + r), 215, 325, GREEN, 44)
    if scale != 1:
        n = int(s * scale)
        small = art.resize((n, n), Image.LANCZOS)
        art = Image.new("RGBA", (s, s), (0, 0, 0, 0))
        art.paste(small, ((s - n) // 2, (s - n) // 2))
    im.alpha_composite(art)
    return im.resize((size, size), Image.LANCZOS)


out = ROOT / "assets/images"
draw(256).save(out / "zerolink-256.png")
draw(96).save(out / "zerolink.png")
res = ROOT / "android/app/src/main/res/drawable-nodpi"
res.mkdir(parents=True, exist_ok=True)
draw(432, rounded=False, scale=0.6).save(res / "icon_foreground.png")
