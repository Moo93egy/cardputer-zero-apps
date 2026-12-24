"""Draws the ZeroNod icon: a nodding face made of a handheld's screen, with a tick for "yes"."""
from pathlib import Path
from PIL import Image, ImageDraw

OUT = Path(__file__).resolve().parent.parent / "assets/images"
BG, BODY, SCREEN, BLUE, GREEN = (13, 16, 23, 255), (242, 244, 248, 255), (26, 31, 43, 255), (90, 176, 255, 255), (76, 217, 138, 255)


def draw(size):
    s = 1024
    im = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    ImageDraw.Draw(im).rounded_rectangle((0, 0, s - 1, s - 1), 220, BG)
    art = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(art)
    d.rounded_rectangle((190, 260, 834, 730), 90, BODY)
    d.rounded_rectangle((250, 320, 774, 590), 50, SCREEN)
    for x in (370, 604):
        d.rounded_rectangle((x, 390, x + 50, 520), 25, BLUE)
    for i in range(6):
        d.rounded_rectangle((262 + i * 86, 640, 262 + i * 86 + 60, 686), 16, SCREEN)
    im.alpha_composite(art.rotate(-8, Image.BICUBIC))
    d = ImageDraw.Draw(im)
    d.ellipse((620, 610, 940, 930), BG)
    d.ellipse((650, 640, 910, 900), GREEN)
    d.line((712, 772, 764, 824, 852, 722), BG, 46, "curve")
    return im.resize((size, size), Image.LANCZOS)


draw(256).save(OUT / "zeronod-256.png")
draw(96).save(OUT / "zeronod.png")
