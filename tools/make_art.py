#!/usr/bin/env python3
"""Draws this repository's pictures: a brick wall at night, street lights, a chalk goal and a ball. Original art, with
nothing from the game; the title is in Lato (ps4/fonts, SIL Open Font License).

    python3 tools/make_art.py banner            docs/images/banner.png, 1600x480
    python3 tools/make_art.py package FOLDER    icon0.png (512x512) and pic1.png (1920x1080), when you have no cover
"""
import math
import os
import random
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
LIME, CHALK, MUTED = (190, 242, 60), (236, 238, 232), (176, 186, 196)


def font(size, name="Lato-Black.ttf"):
    return ImageFont.truetype(os.path.join(ROOT, "ps4", "fonts", name), size)


def light(size, x, y, r, strength):
    """A soft round light as a mask."""
    m = Image.new("L", size, 0)
    ImageDraw.Draw(m).ellipse([x - r, y - r, x + r, y + r], fill=strength)
    return m.filter(ImageFilter.GaussianBlur(r * 0.45))


def wall(w, h, floor, lights):
    rnd = random.Random(4)
    im = Image.new("RGB", (w, h), (17, 20, 27))
    d = ImageDraw.Draw(im)
    bh, bw = max(14, h // 22), max(34, h // 9)
    for row in range(floor // bh + 1):
        for col in range(-1, w // bw + 2):
            x, y = col * bw + (bw // 2 if row % 2 else 0), row * bh
            v = rnd.randint(-7, 9)
            d.rectangle([x + 1, y + 1, x + bw - 2, y + bh - 2], fill=(58 + v, 48 + v, 52 + v))
    d.rectangle([0, floor, w, h], fill=(30, 33, 40))
    for _ in range(w * (h - floor) // 160):
        x, y = rnd.randrange(w), rnd.randrange(floor, h)
        d.point((x, y), fill=(rnd.randint(36, 62),) * 3)
    d.line([(0, floor), (w, floor)], fill=(12, 14, 18), width=max(3, h // 110))
    glow = Image.new("L", (w, h), 0)
    for x, y, r, s in lights:
        glow = ImageChops.lighter(glow, light((w, h), x, y, r, s))
    bright = im.point(lambda p: min(255, int(p * 2.5)))
    bright = Image.blend(bright, Image.new("RGB", (w, h), (255, 196, 110)), 0.16)
    return Image.composite(bright, im.point(lambda p: int(p * 0.55)), glow)


def chalk(im, lines, width, colour=CHALK):
    """Lines with the broken edge of chalk on brick."""
    rnd = random.Random(9)
    m = Image.new("L", im.size, 0)
    d = ImageDraw.Draw(m)
    for (x0, y0), (x1, y1) in lines:
        n = max(2, int(math.hypot(x1 - x0, y1 - y0) / 2))
        for i in range(n + 1):
            x, y = x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n
            for _ in range(5):
                a, b = x + rnd.gauss(0, width * 0.34), y + rnd.gauss(0, width * 0.34)
                r = rnd.uniform(0.5, max(0.8, width * 0.17))
                d.ellipse([a - r, b - r, a + r, b + r], fill=rnd.randint(110, 230))
    im.paste(Image.new("RGB", im.size, colour), (0, 0), m)


def ball(im, cx, cy, r):
    """A plain ball: a sphere with the pentagons of an icosahedron's corners, lit from the upper left."""
    s = 3
    n = int(r * s)
    phi = (1 + 5 ** 0.5) / 2
    corners = [(0, a, b * phi) for a in (-1, 1) for b in (-1, 1)]
    corners = [c[i:] + c[:i] for c in corners for i in range(3)]
    ln = math.sqrt(1 + phi * phi)
    ax, ay = 0.42, 0.55
    spun = []
    for x, y, z in corners:
        x, y, z = x / ln, y / ln, z / ln
        y, z = y * math.cos(ax) - z * math.sin(ax), y * math.sin(ax) + z * math.cos(ax)
        x, z = x * math.cos(ay) + z * math.sin(ay), -x * math.sin(ay) + z * math.cos(ay)
        spun.append((x, y, z))
    pic = Image.new("RGBA", (2 * n, 2 * n), (0, 0, 0, 0))
    px = pic.load()
    for j in range(2 * n):
        for i in range(2 * n):
            x, y = (i - n + 0.5) / n, (j - n + 0.5) / n
            q = x * x + y * y
            if q >= 1:
                continue
            z = math.sqrt(1 - q)
            dots = sorted((x * a + y * b + z * c for a, b, c in spun), reverse=True)
            dark = dots[0] > 0.935
            seam = not dark and dots[0] - dots[1] < 0.012
            shade = 0.30 + 0.78 * max(0.0, -0.50 * x - 0.62 * y + 0.60 * z)
            base = (34, 38, 46) if dark else (120, 124, 130) if seam else (240, 242, 238)
            px[i, j] = tuple(min(255, int(c * shade)) for c in base) + (255,)
    pic = pic.resize((2 * int(r), 2 * int(r)), Image.LANCZOS)
    shadow = Image.new("L", im.size, 0)
    ImageDraw.Draw(shadow).ellipse([cx - r * 0.9, cy + r * 0.86, cx + r * 1.25, cy + r * 1.12], fill=190)
    im.paste(Image.new("RGB", im.size, (6, 7, 10)), (0, 0), shadow.filter(ImageFilter.GaussianBlur(r * 0.09)))
    im.paste(pic, (int(cx - r), int(cy - r)), pic)


def goal(x0, y0, x1, floor):
    return [((x0, floor), (x0, y0)), ((x0, y0), (x1, y0)), ((x1, y0), (x1, floor))]


def net(x0, y0, x1, floor, step):
    lines = [((x, y0), (x, floor)) for x in range(int(x0 + step), int(x1), int(step))]
    return lines + [((x0, y), (x1, y)) for y in range(int(y0 + step), int(floor), int(step))]


def scene(w, h, gx0, gy0, gx1, floor, bx, by, br, lights):
    im = wall(w, h, floor, lights)
    chalk(im, net(gx0, gy0, gx1, floor, (gx1 - gx0) / 9), h / 190, (150, 156, 150))
    chalk(im, goal(gx0, gy0, gx1, floor), h / 42)
    ball(im, bx, by, br)
    return im


def banner():
    w, h, floor = 1600, 480, 386
    im = scene(w, h, 96, 104, 596, floor, 476, 352, 74, [(330, 130, 330, 255), (1180, 60, 380, 130)])
    d = ImageDraw.Draw(im)
    d.text((706, 118), "FIFA STREET", font=font(118), fill=CHALK)
    d.rectangle([712, 262, 712 + 150, 270], fill=LIME)
    d.text((710, 292), "The 2012 Xbox 360 game, recompiled for the PS4", font=font(35, "Lato-Regular.ttf"), fill=MUTED)
    out = os.path.join(ROOT, "docs", "images", "banner.png")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    im.save(out, optimize=True)


def package(folder):
    icon = scene(512, 512, 56, 70, 456, 400, 330, 372, 78, [(250, 150, 260, 255)])
    ImageDraw.Draw(icon).text((256, 474), "STREET", font=font(58), fill=LIME, anchor="mm")
    icon.save(os.path.join(folder, "icon0.png"))
    scene(1920, 1080, 230, 230, 1230, 880, 1010, 806, 160, [(720, 330, 760, 230)]).save(os.path.join(folder, "pic1.png"))


if sys.argv[1:] == ["banner"]:
    banner()
elif len(sys.argv) == 3 and sys.argv[1] == "package":
    package(sys.argv[2])
else:
    raise SystemExit(__doc__)
