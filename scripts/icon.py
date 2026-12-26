"""Draws port/origins.ico: the launcher's two worlds in one round shield, with the chain between them.

    python scripts/icon.py        (needs Pillow; only for a change of the icon)
"""
from pathlib import Path

from PIL import Image, ImageDraw

S = 1024                                   # drawn at this, then made smaller
SEAM = ((600, 0), (424, S))                # top and bottom of the line between the worlds
INK, EDGE = (11, 13, 16, 255), (203, 182, 142, 255)


def bands(stops):
    """A picture of S x S that goes from colour to colour, top to bottom."""
    im = Image.new("RGBA", (1, S))
    for y in range(S):
        at = y / S
        for (a, ca), (b, cb) in zip(stops, stops[1:]):
            if a <= at <= b:
                k = (at - a) / (b - a)
                im.putpixel((0, y), tuple(round(p + (q - p) * k) for p, q in zip(ca, cb)) + (255,))
                break
    return im.resize((S, S))


def draw(small):
    sun = bands([(0, (74, 24, 18)), (.62, (232, 120, 40)), (.63, (120, 42, 22)), (1, (28, 10, 9))])
    d = ImageDraw.Draw(sun)
    d.pieslice((190, 330, 820, 960), 180, 360, fill=(255, 226, 166, 255))
    d.rectangle((0, 645, S, S), fill=(74, 24, 16, 255))
    if not small:
        for i in range(5):
            d.rectangle((250 + 26 * i, 690 + 52 * i, 700, 708 + 52 * i), fill=(240, 160, 80, 255))
    storm = bands([(0, (8, 30, 38)), (.65, (58, 128, 130)), (1, (6, 28, 36))])
    d = ImageDraw.Draw(storm)
    x, ink = 722, (233, 251, 246, 255)     # the trident, light: it has to be read at 16 pixels
    w = 56 if small else 36
    d.rectangle((x - w // 2, 250, x + w // 2, S), fill=ink)
    d.polygon([(x, 130), (x + 62, 280), (x - 62, 280)], fill=ink)
    d.arc((x - 150, 210, x + 150, 510), 0, 180, fill=ink, width=w + 8)
    for side in (-1, 1):
        t = x + side * (150 - w // 2)
        d.polygon([(t, 210), (t + 52, 370), (t - 52, 370)], fill=ink)
    left = Image.new("L", (S, S), 0)
    ImageDraw.Draw(left).polygon([(0, 0), SEAM[0], SEAM[1], (0, S)], fill=255)
    im = Image.composite(sun, storm, left)
    d = ImageDraw.Draw(im)
    d.line(SEAM, fill=INK, width=64 if small else 44)
    d.line(SEAM, fill=EDGE, width=40 if small else 22)
    round_ = Image.new("L", (S, S), 0)
    ImageDraw.Draw(round_).ellipse((8, 8, S - 8, S - 8), fill=255)
    out = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    out.paste(im, (0, 0), round_)
    ImageDraw.Draw(out).ellipse((8, 8, S - 8, S - 8), outline=EDGE, width=60 if small else 34)
    return out


def main():
    sizes = [256, 128, 64, 48, 32, 24, 20, 16]
    pictures = [draw(n <= 32).resize((n, n), Image.LANCZOS) for n in sizes]
    pictures[0].save(Path(__file__).resolve().parent.parent / "port" / "origins.ico", append_images=pictures[1:],
                     sizes=[(n, n) for n in sizes])


if __name__ == "__main__":
    main()
