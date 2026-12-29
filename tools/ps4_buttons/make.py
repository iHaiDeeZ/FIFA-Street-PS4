#!/usr/bin/env python3
"""Draws the PlayStation button symbols that ps4/button_art.cpp puts in place of the game's Xbox ones.

  make.py DISC OUT.bin [--preview OUT.png]

Every picture replaces one of the game's textures, which is recognized by the hash of its pixels, and has the same
size and format (DXT5, tiled as the Xbox 360's GPU wants it). The symbols and the controller are drawn here. Only the
37 trick pictures come from the disc, which holds a PlayStation 3 set of them that the Xbox version never shows.

OUT.bin: "FSB1", the number of pictures, 8 bytes of zeros; for each {u64 hash, u32 size, u32 offset, char name[24]},
sorted by hash; the pixels.
"""
import argparse
import os
import struct
import zlib

import numpy as np
from PIL import Image, ImageDraw, ImageFont

SS = 16  # drawn this many times larger, then scaled down
FONT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../ps4/fonts/Lato-Black.ttf")
RING = (0xF7, 0xF7, 0xF7, 0xBA)
BLACK = (0, 0, 0, 255)
WHITE = (255, 255, 255, 255)
CROSS, CIRCLE, SQUARE, TRIANGLE = (0x7C, 0xB2, 0xE8, 255), (0xFF, 0x66, 0x66, 255), (0xFF, 0x92, 0xD0, 255), (0x40, 0xE2, 0xA0, 255)


class Canvas:
    """A picture of w x h texels, drawn in texels. A shape replaces what is below it (no blending of its alpha)."""

    def __init__(self, w, h):
        self.w, self.h = w, h
        self.im = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
        self.d = ImageDraw.Draw(self.im)

    def _s(self, *v):
        return [a * SS for a in v]

    def disc(self, x, y, r, fill):
        self.d.ellipse(self._s(x - r, y - r, x + r, y + r), fill=fill)

    def ring(self, x, y, r, width, fill):
        self.d.ellipse(self._s(x - r, y - r, x + r, y + r), outline=fill, width=round(width * SS))

    def box(self, x0, y0, x1, y1, r, fill):
        self.d.rounded_rectangle(self._s(x0, y0, x1, y1), radius=r * SS, fill=fill)

    def poly(self, points, fill):
        self.d.polygon([(x * SS, y * SS) for x, y in points], fill=fill)

    def line(self, points, width, fill):
        self.d.line([(x * SS, y * SS) for x, y in points], fill=fill, width=round(width * SS), joint="curve")
        for x, y in points:
            self.disc(x, y, width / 2, fill)

    def text(self, s, x, y, height, fill, condense=0.86):
        """s with its middle at x, y; height is that of the capitals"""
        font = ImageFont.truetype(FONT, round(height * SS / 0.72))
        x0, y0, x1, y1 = font.getbbox(s)
        t = Image.new("L", (x1 - x0 + 4, y1 - y0 + 4), 0)
        ImageDraw.Draw(t).text((2 - x0, 2 - y0), s, font=font, fill=255)
        t = t.resize((max(1, round(t.width * condense)), t.height), Image.LANCZOS)
        self.im.paste(Image.new("RGBA", t.size, fill), (round(x * SS - t.width / 2), round(y * SS - t.height / 2)), t)

    def done(self):
        """scaled down; colors are averaged by their alpha, so no dark edges"""
        a = np.asarray(self.im).astype(np.float64).reshape(self.h, SS, self.w, SS, 4)
        alpha = a[..., 3:4]
        s = alpha.sum((1, 3))
        rgb = (a[..., :3] * alpha).sum((1, 3)) / np.maximum(s, 1e-9)
        return np.concatenate([rgb, s / (SS * SS)], -1)


# ---- the symbols ----------------------------------------------------------------------------------------------------
def face(symbol, w=26, h=26):
    def draw(c):
        x, y, r = w / 2 - .4, h / 2 - .4, min(w, h) / 2 - .4
        c.disc(x, y, r, RING)
        c.disc(x, y, r - 1.9, BLACK)
        k = r * .46
        t = r * .19
        if symbol == "cross":
            c.line([(x - k, y - k), (x + k, y + k)], t, CROSS)
            c.line([(x - k, y + k), (x + k, y - k)], t, CROSS)
        elif symbol == "circle":
            c.ring(x, y, k * 1.22 + t / 2, t, CIRCLE)
        elif symbol == "square":
            k *= .98
            c.line([(x - k, y - k), (x + k, y - k), (x + k, y + k), (x - k, y + k), (x - k, y - k)], t, SQUARE)
        elif symbol == "triangle":
            k *= 1.32
            y += k * .13
            c.line([(x, y - k), (x + k * .92, y + k * .62), (x - k * .92, y + k * .62), (x, y - k)], t, TRIANGLE)
    return draw


def shoulder(label, w, h):  # L1, R1: a low rounded bar
    def draw(c):
        c.box(.3, .3 + 1, w - 1.0, h - 1.4, 5.2, RING)
        c.box(2.2, 2.2 + 1, w - 2.9, h - 3.3, 3.6, BLACK)
        c.text(label, w / 2 - .3, h / 2 - .1, h * .5, WHITE)
    return draw


def trigger(label, w, h):  # L2, R2: higher, round at the top
    def draw(c):
        def shape(e, fill):
            r = 8.2 - e
            c.box(1 + e, .3 + e, w - 1.6 - e, h * .8, r, fill)
            c.box(1 + e, h * .45, w - 1.6 - e, h - .8 - e, max(3.4 - e * .7, .8), fill)
        shape(0, RING)
        shape(1.9, BLACK)
        c.text(label, w / 2 - .3, h / 2 + .4, h * .44, WHITE)
    return draw


def stick(label, w, h, press=False):  # the stick from above
    def draw(c):
        x, y, r = w / 2 - .4, h / 2 - .4, min(w, h) / 2 - .4
        c.disc(x, y, r, RING)
        c.disc(x, y, r - 1.9, BLACK)
        c.text(label, x, y, r * .92, WHITE)
    return draw


def stick_side(label, w, h, press):  # the wide pill the game uses in texts; press: an arrow from above
    def draw(c):
        x = 20.0 if w < 42 else 20.6
        top, bottom = (6.2, h - 1.8) if press else (2.0, h - 6.0)
        r = (bottom - top) / 2
        c.box(x - 15, top, x + 15, bottom, r, RING)
        c.box(x - 13.1, top + 1.9, x + 13.1, bottom - 1.9, r - 1.9, BLACK)
        c.text(label, x, (top + bottom) / 2 + (.8 if press else 0), r * (.98 if press else 1.0), WHITE)
        if press:
            c.poly([(x - 7, .2), (x + 7, .2), (x, 9.6)], RING)
            c.poly([(x - 3.9, 1.9), (x + 3.9, 1.9), (x, 7.2)], BLACK)
    return draw


def options(c):  # the Options button: a bar with three lines
    c.box(.3, 2.2, 25.8, 19.2, 8.4, RING)
    c.box(2.2, 4.1, 23.9, 17.3, 6.5, BLACK)
    for y in (7.4, 10.7, 14.0):
        c.box(8.0, y - .85, 18.1, y + .85, .8, WHITE)


def touchpad(c):  # the touch pad, pressed
    c.box(.3, 1.2, 26.2, 20.4, 4.4, RING)
    c.box(2.2, 3.1, 24.3, 18.5, 2.7, BLACK)
    c.box(5.0, 5.8, 21.5, 15.8, 1.6, (0x70, 0x70, 0x70, 255))
    c.disc(13.25, 10.8, 3.0, WHITE)


def home(c):  # the PS button
    c.disc(14, 14, 13.6, RING)
    c.disc(14, 14, 11.7, BLACK)
    c.text("PS", 14, 14, 10.5, WHITE)


def dpad(c):  # four separate keys, pointing inwards
    x = y = 15.1
    c.disc(x, y, 14.9, RING)
    c.disc(x, y, 13.0, BLACK)
    for ux, uy in ((0, -1), (1, 0), (0, 1), (-1, 0)):
        p = [(-2.9, 10.4), (2.9, 10.4), (2.9, 5.0), (0, 2.1), (-2.9, 5.0)]
        c.poly([(x + ux * b - uy * a, y + uy * b + ux * a) for a, b in p], (0xF7, 0xF7, 0xF7, 235))


# ---- the controller -------------------------------------------------------------------------------------------------
def spline(points, n=14):  # closed Catmull-Rom curve
    out, k = [], len(points)
    p = np.array(points, float)
    for i in range(k):
        a, b, c_, d = p[i - 1], p[i], p[(i + 1) % k], p[(i + 2) % k]
        for t in np.linspace(0, 1, n, endpoint=False):
            out.append(tuple(.5 * (2 * b + (c_ - a) * t + (2 * a - 5 * b + 4 * c_ - d) * t * t + (3 * b - a - 3 * c_ + d) * t ** 3)))
    return out


HALF = [(33, 4.2), (27, 3.6), (22, 1.6), (15, 2.2), (10.5, 6.5), (7.6, 15), (4.2, 28), (1.2, 42), (.6, 53), (3.2, 61.5), (9.5, 64),
        (15, 59.5), (19.5, 51.5), (24, 46), (30, 43.6), (40, 43.4)]  # in hundredths of the width; the DualShock 4's left half
OUTLINE = HALF + [(100 - x, y) for x, y in reversed(HALF)]


def controller(x, y, w, h, body, light):
    """A DualShock 4 in the box x, y, w, h. body: (upper color, lower color); light: a white one with black keys, or
    None for only the outline."""
    def draw(c):
        kx, ky = w / 100, h / 65
        at = lambda px, py: (x + px * kx, y + py * ky)
        k = min(kx, ky)
        shape = [at(*p) for p in spline(OUTLINE)]
        if light is None:
            c.poly(shape, body[0])
            return
        mask = Image.new("L", c.im.size, 0)
        ImageDraw.Draw(mask).polygon([(a * SS, b * SS) for a, b in shape], fill=255)
        g = np.linspace(0, 1, c.im.height)[:, None]
        t = np.clip((g * c.h - y) / h, 0, 1)
        up, low = np.array(body[0], float), np.array(body[1], float)
        grad = np.broadcast_to((up * (1 - t) + low * t)[:, None, :], (c.im.height, c.im.width, 4)).astype(np.uint8)
        c.im.paste(Image.fromarray(grad, "RGBA"), (0, 0), mask)
        c.d = ImageDraw.Draw(c.im)
        edge = (0xFF, 0xFF, 0xFF, 255) if light else (0x5C, 0x5C, 0x64, 255)
        c.line(shape + shape[:1], .9 * k if not light else 1.0 * k, edge)
        dark = (0x12, 0x12, 0x14, 255)
        # touch pad and light bar
        ax, ay = at(32.5, 5.5)
        bx, by = at(67.5, 22.5)
        c.box(ax, ay, bx, by, 2.2 * k, (0x2A, 0x2A, 0x2E, 255) if light else (0x4A, 0x4A, 0x52, 255))
        if not light:
            c.box(ax + .8 * k, ay + .8 * k, bx - .8 * k, by - .8 * k, 1.6 * k, (0x26, 0x26, 0x2B, 255))
        # sticks
        for sx in (34.5, 65.5):
            px, py = at(sx, 34.5)
            c.disc(px, py, 8.4 * k, dark)
            c.disc(px, py, 6.2 * k, (0xE4, 0xE4, 0xE4, 255) if light else (0x3E, 0x3E, 0x44, 255))
            c.disc(px, py, 4.3 * k, dark if light else (0x26, 0x26, 0x2A, 255))
        # direction keys
        px, py = at(18.5, 20)
        c.disc(px, py, 9.3 * k, dark)
        for ux, uy in ((0, -1), (1, 0), (0, 1), (-1, 0)):
            p = [(-2.2, 7.4), (2.2, 7.4), (2.2, 3.6), (0, 1.6), (-2.2, 3.6)]
            c.poly([(px + (ux * b - uy * a) * k, py + (uy * b + ux * a) * k) for a, b in p],
                   (0xE8, 0xE8, 0xE8, 255) if light else (0x6C, 0x6C, 0x74, 255))
        # the four buttons
        px, py = at(81.5, 20)
        c.disc(px, py, 9.3 * k, dark)
        for ux, uy, color in ((0, -1, TRIANGLE), (1, 0, CIRCLE), (0, 1, CROSS), (-1, 0, SQUARE)):
            c.disc(px + ux * 5.5 * k, py + uy * 5.5 * k, 2.7 * k, (0xE8, 0xE8, 0xE8, 255) if light else color)
        # Share, Options, PS
        for sx in (28.6, 71.4):
            px, py = at(sx, 10)
            c.box(px - .9 * k, py - 2.1 * k, px + .9 * k, py + 2.1 * k, .9 * k, dark if light else (0x7A, 0x7A, 0x82, 255))
        px, py = at(50, 34.5)
        c.disc(px, py, 2.6 * k, dark if light else (0x7A, 0x7A, 0x82, 255))
    return draw


LIGHT = ((0xF4, 0xF4, 0xF6, 255), (0xC4, 0xC4, 0xC8, 255))
DARK = ((0x3A, 0x3A, 0x40, 255), (0x18, 0x18, 0x1B, 255))


KEY, RIM, HOLE, LABEL = (0x2B, 0x2B, 0x31, 255), (0x57, 0x57, 0x60, 255), (0x10, 0x10, 0x12, 255), (0xB4, 0xB4, 0xBC, 255)


def ellipse(c, x, y, rx, ry, fill):
    c.d.ellipse(c._s(x - rx, y - ry, x + rx, y + ry), fill=fill)


def large_stick(c, x, y, r):
    for k, fill in ((1, HOLE), (.82, RIM), (.77, (0x35, 0x35, 0x3B, 255)), (.55, (0x22, 0x22, 0x26, 255))):
        c.disc(x, y, r * k, fill)


def large_dpad(c, x, y, flat=1.):
    """flat: how much less high than wide, seen at an angle"""
    ellipse(c, x, y, 33 + 4 * (1 - flat), 33 * flat, HOLE)
    for ux, uy in ((0, -1), (1, 0), (0, 1), (-1, 0)):
        turn = lambda q: [(x + ux * b - uy * a, y + (uy * b + ux * a) * flat) for a, b in q]
        c.poly(turn([(-8.5, 28.5), (8.5, 28.5), (8.5, 14), (0, 5.5), (-8.5, 14)]), RIM)
        c.poly(turn([(-7.2, 27.2), (7.2, 27.2), (7.2, 14.5), (0, 7.4), (-7.2, 14.5)]), KEY)
        c.poly(turn([(-3.2, 20), (3.2, 20), (0, 25)]), LABEL)


def large_buttons(c, px, py, dx, dy):
    ellipse(c, px, py, dx + 13.5, dy + 13.5, HOLE)
    for ux, uy, symbol in ((0, -1, "triangle"), (1, 0, "circle"), (0, 1, "cross"), (-1, 0, "square")):
        x, y, q = px + ux * dx, py + uy * dy, 4.9
        c.disc(x, y, 11.6, RIM)
        c.disc(x, y, 10.4, (0x1E, 0x1E, 0x22, 255))
        if symbol == "cross":
            c.line([(x - q, y - q), (x + q, y + q)], 1.9, CROSS)
            c.line([(x - q, y + q), (x + q, y - q)], 1.9, CROSS)
        elif symbol == "circle":
            c.ring(x, y, 6.8, 1.9, CIRCLE)
        elif symbol == "square":
            c.line([(x - q, y - q), (x + q, y - q), (x + q, y + q), (x - q, y + q), (x - q, y - q)], 1.9, SQUARE)
        else:
            c.line([(x, y - 6.4), (x + 6, y + 4), (x - 6, y + 4), (x, y - 6.4)], 1.9, TRIANGLE)


def large_middle(c, x, pad_top, pad_bottom, pad_half, small_y, ps_y):
    """touch pad with the light bar's glow, speaker, Share, Options, PS"""
    c.box(x - pad_half, pad_top, x + pad_half, pad_bottom, 7, (0x60, 0x60, 0x69, 255))
    c.box(x - pad_half + 1.5, pad_top + 1.5, x + pad_half - 1.5, pad_bottom - 1.5, 5.8, (0x24, 0x24, 0x29, 255))
    c.box(x - pad_half + 14, pad_top + 4.5, x + pad_half - 14, pad_top + 8, 1.7, (0x3C, 0x8C, 0xFF, 255))
    for i in range(-2, 3):
        c.disc(x + i * 6, pad_bottom + (ps_y - 9.4 - pad_bottom) * .4, 1.2, HOLE)
    for px in (x - pad_half - 12.5, x + pad_half + 12.5):
        c.box(px - 3.4, small_y - 7.5, px + 3.4, small_y + 7.5, 3.4, RIM)
        c.box(px - 2.2, small_y - 6.3, px + 2.2, small_y + 6.3, 2.2, HOLE)
    c.disc(x, ps_y, 9.4, RIM)
    c.disc(x, ps_y, 8.1, HOLE)
    c.text("PS", x, ps_y, 6.2, LABEL)


def large_controller(c):
    """The one on the Customise Controls screen: the small one's shape with everything that can be read at this size."""
    x, y, w, h = 28, 14, 340, 219
    k = w / 100
    at = lambda px, py: (x + px * k, y + py * h / 65)
    # L2, R2 and L1, R1 behind the body
    for m in (0, 1):
        side = lambda px: 100 - px if m else px
        ax, bx = sorted((at(side(13), 0)[0], at(side(28), 0)[0]))
        c.box(ax, y - 12, bx, y + 24, 9, RIM)
        c.box(ax + 1.4, y - 10.6, bx - 1.4, y + 24, 7.6, KEY)
        ax, bx = sorted((at(side(11.2), 0)[0], at(side(29), 0)[0]))
        c.box(ax, y - .5, bx, y + 24, 6, RIM)
        c.box(ax + 1.4, y + .9, bx - 1.4, y + 24, 4.6, (0x20, 0x20, 0x25, 255))
    controller(x, y, w, h, ((0x46, 0x46, 0x4D, 255), (0x17, 0x17, 0x1A, 255)), False)(c)
    large_middle(c, *at(50, 5.2), at(0, 23)[1], 17.5 * k, at(0, 10)[1], at(0, 34.5)[1])
    large_stick(c, *at(34.5, 34.5), 30)
    large_stick(c, *at(65.5, 34.5), 30)
    large_dpad(c, *at(18.5, 20))
    large_buttons(c, *at(81.5, 20), 20.5, 20.5)


def help_controller(c):
    """The one with lines to its buttons (loading screen, game manual). The game draws those lines for the DualShock 3 of
    the PlayStation 3 version, seen from the front, so every button is where that one has it."""
    half = [(200, 78), (150, 78), (118, 76), (92, 68), (62, 72), (38, 96), (20, 136), (10, 180), (9, 214), (20, 238), (42, 246),
            (66, 239), (88, 226), (120, 222), (160, 222), (200, 222)]
    shape = [(x, y) for x, y in half] + [(400 - x, y) for x, y in reversed(half[1:-1])]
    for m in (0, 1):
        for x0, y0, x1, y1, radius, fill in ((55, 25, 106, 60, 11, KEY), (45, 49, 108, 96, 11, (0x33, 0x33, 0x3A, 255))):
            if m:
                x0, x1 = 400 - x1, 400 - x0
            c.box(x0, y0, x1, y1, radius, RIM)
            c.box(x0 + 1.5, y0 + 1.5, x1 - 1.5, y1, radius - 1.5, fill)
    outline = spline(shape)
    mask = Image.new("L", c.im.size, 0)
    ImageDraw.Draw(mask).polygon([(a * SS, b * SS) for a, b in outline], fill=255)
    f = np.clip((np.linspace(0, c.h, c.im.height) - 68) / 178, 0, 1)[:, None, None]
    up, low = np.array((0x46, 0x46, 0x4D, 255.)), np.array((0x17, 0x17, 0x1A, 255.))
    c.im.paste(Image.fromarray(np.broadcast_to(up * (1 - f) + low * f, (c.im.height, c.im.width, 4)).astype(np.uint8), "RGBA"), (0, 0), mask)
    c.d = ImageDraw.Draw(c.im)
    c.line(outline + outline[:1], 3, (0x5C, 0x5C, 0x64, 255))
    large_middle(c, 200, 84, 141, 59, 104, 186)
    large_stick(c, 140, 200, 30)
    large_stick(c, 260, 200, 30)
    large_dpad(c, 80, 150, .8)
    large_buttons(c, 322, 152, 34, 22.5)


def left_stick_help(c):  # the player's stick with its eight directions (128 x 128, 70 used)
    x = y = 34.8
    for i in range(8):
        a = np.pi / 4 * i
        ux, uy = np.sin(a), -np.cos(a)
        p = [(0, 34.4), (7.4, 26.2), (3.5, 26.2), (3.5, 19.8), (-3.5, 19.8), (-3.5, 26.2), (-7.4, 26.2)]
        c.poly([(x + ux * b - uy * s, y + uy * b + ux * s) for s, b in p], (0xB8, 0xB8, 0xBC, 150))
    c.disc(x, y, 16.6, (0xC8, 0xC8, 0xCC, 220))
    c.disc(x, y, 14.6, BLACK)
    c.text("L", x, y, 15, WHITE)


def right_stick_white(c):
    c.disc(31.4, 31.4, 31.2, (0xEC, 0xEC, 0xEC, 255))
    c.text("R", 31.4, 31.4, 24, (0x10, 0x10, 0x10, 255))


# hash of the Xbox picture, name, size, pitch, the part that is shown, what to draw
ART = [
    ("40826afbe01f08be", "a: cross", 32, 32, 26, 26, face("cross")),
    ("f98575b6145226cc", "b: circle", 32, 32, 26, 26, face("circle")),
    ("128bfa9350260a66", "x: square", 32, 32, 26, 26, face("square")),
    ("207749b303f9cbd3", "y: triangle", 32, 32, 26, 26, face("triangle")),
    ("35686134aba62409", "lb: L1", 64, 32, 33, 22, shoulder("L1", 33, 22)),
    ("e71ca7a8ee1cfef8", "rb: R1", 64, 32, 33, 22, shoulder("R1", 33, 22)),
    ("5c562729659a6094", "lt: L2", 32, 32, 26, 24, trigger("L2", 26, 24)),
    ("068cfd9b67b5a49f", "rt: R2", 32, 32, 26, 24, trigger("R2", 26, 24)),
    ("034ad8ecade905d4", "ltrt: L2", 32, 32, 30, 28, trigger("L2", 30, 28)),
    ("8600374b9f6e19b1", "ltrt: R2", 32, 32, 30, 28, trigger("R2", 30, 28)),
    ("aea861f71185c9e8", "start: Options", 32, 32, 27, 22, options),
    ("03fe4efeb1484623", "select: touch pad", 32, 32, 27, 22, touchpad),
    ("83cfe38851151bb5", "hud: PS", 32, 32, 29, 29, home),
    ("811641a1826fb5e2", "dpad", 32, 32, 31, 31, dpad),
    ("48c94a8c9a7b9cea", "las: L", 64, 32, 43, 31, stick_side("L", 43, 31, False)),
    ("9e3025cabb7a5304", "ras: R", 64, 32, 43, 31, stick_side("R", 43, 31, False)),
    ("4e2cb150d822a8bd", "l3: L3", 64, 32, 41, 28, stick_side("L3", 41, 28, True)),
    ("1e8e15cce2ded9c2", "r3: R3", 64, 32, 41, 28, stick_side("R3", 41, 28, True)),
    ("a57a663c545709e5", "las_*: L", 32, 32, 32, 31, stick("L", 32, 31)),
    ("9025008f5042a055", "ras_*: R", 32, 32, 32, 31, stick("R", 32, 31)),
    ("fa75eab2d2f84492", "las_none: L", 32, 32, 25, 24, stick("L", 25, 24)),
    ("50fb936fbc433e9f", "ras_none: R", 32, 32, 25, 24, stick("R", 25, 24)),
    ("deaa5e9f52dd232b", "lpad: L", 128, 128, 70, 70, left_stick_help),
    ("375aa7c68c6684cd", "lpad: R", 64, 64, 63, 63, right_stick_white),
    ("e41ab35616a1f557", "controller, large", 512, 256, 396, 240, large_controller),
    ("d1edabf87d515af5", "controller, help", 512, 256, 400, 250, help_controller),
    ("1c01126d2a3bd666", "controller, small", 128, 128, 92, 65, controller(1.2, 1.5, 89, 61.5, DARK, False)),
    ("629c077a807799bc", "controller, dark", 256, 128, 130, 92, controller(2.5, 2.5, 124.5, 86, DARK, False)),
    ("5b649ab9dbdf9a26", "controller, shadow", 128, 64, 91, 64, controller(1, 1, 88, 61.5, [(0x7A, 0x7C, 0x86, 200)], None)),
    ("910d015144e72010", "controller, light", 64, 64, 64, 46, controller(1.2, .8, 60.5, 43.5, LIGHT, True)),
    ("3aded8315a7837ec", "controller, light 2", 64, 64, 64, 46, controller(1.2, .8, 60.5, 43.5, LIGHT, True)),
    ("796c2109a1e519bb", "controller, shadow 2", 64, 64, 64, 46, controller(1.2, .8, 60.5, 43.5, [(0x9A, 0x9A, 0xA6, 160)], None)),
]

# the trick list's pictures, for tricks 39 to 75 (40 and 47 are the same)
TRICKS = """ceb4a5b8917e4798 a23c7ac6fae816be 29bd24f3971ee6de 612054de3b77b234 b3cfd1f228393d7b f21acb31de8e61ad
7363d2f37347c0d2 4b07dd1dcb3f358e a23c7ac6fae816be 9f655447e028bc55 50ea124e7a8f090c a8e3aa0ceefd3a18 9ce76df3e189252c
ddfcbae89891489d d34667f98e7219fe 4dfdbf9e802519ba 387a7df95ae75cd8 c9b6b2e08aff2c02 1c7dd98a528c0c3d b31d5895817155e6
e903deb61ef0bbcf 9a75d9b5dd86eb20 5d52466b857a933f 704d99d4a0885be8 63437307b15aea39 429e4f540e73e4c9 a83de4abfa3eba16
f248b500566c225b a35934c89bb0a255 59e83b1fa73622b3 6b485c6e73b82a57 14c4532f839c6fda 550266e58c9c8a90 6944fafa995d7fd5
e15332b8f46aaaf2 e6ca8fb66620d950 1525678d1e0729f9""".split()


# ---- the disc -------------------------------------------------------------------------------------------------------
class Big:
    def __init__(self, path):
        self.f = open(path, "rb")
        head = self.f.read(16)
        assert head[:3] == b"BIG", path
        count, size = struct.unpack(">II", head[8:16])
        toc, p, self.files = self.f.read(size), 0, {}
        for _ in range(count):
            offset, length = struct.unpack_from(">II", toc, p)
            end = toc.index(0, p + 8)
            self.files[toc[p + 8:end].decode("latin1")] = (offset, length)
            p = end + 1

    def read(self, name):
        offset, length = self.files[name]
        self.f.seek(offset)
        d = self.f.read(length)
        if d[:8] != b"chunkzip":
            return d
        total, _, blocks = struct.unpack(">III", d[12:24])
        p, out = 40, b""
        for i in range(blocks):
            while i and (p + 8) % 16:
                p += 1
            size, kind = struct.unpack_from(">II", d, p)
            p += 8
            out += zlib.decompress(d[p:p + size], -15) if kind == 1 else d[p:p + size]
            p += size
        assert len(out) == total
        return out


def trick(big, number):
    import io
    im = Image.open(io.BytesIO(big.read("data/ui/imgassets/tricks/ps3/trick_%d_on.dds" % number))).convert("RGBA")
    a = np.asarray(im).astype(np.float64).copy()
    # These are the ones for a green background, with dark green and black arrows; the list has bright arrows. Only the
    # arrows are (nearly) opaque.
    t = np.maximum(np.clip((a[..., 1] - a[..., 0] - 4) / 24, 0, 1), np.clip((a[..., 3] - 140) / 60, 0, 1))[..., None]
    a[..., :3] = a[..., :3] * (1 - t) + np.array([0x46, 0xE8, 0x6E]) * t
    return a


# ---- DXT5, tiled ----------------------------------------------------------------------------------------------------
def dxt5(a):
    """h x w x 4 (0..255) to the blocks, by row"""
    h, w = a.shape[:2]
    b = a.reshape(h // 4, 4, w // 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 4)
    out = []
    for px in b:
        al = np.clip(np.rint(px[:, 3]), 0, 255)
        hi, lo = int(al.max()), int(al.min())
        if hi == lo:
            alpha = struct.pack("<BB", hi, lo) + b"\0" * 6
        else:
            pal = np.array([hi, lo] + [((7 - i) * hi + i * lo) // 7 for i in range(1, 7)], float)
            idx = np.abs(al[:, None] - pal[None]).argmin(1)
            alpha = struct.pack("<BB", hi, lo) + sum(int(v) << (3 * i) for i, v in enumerate(idx)).to_bytes(6, "little")
        wt = px[:, 3] / 255 + 1e-4
        rgb = px[:, :3]
        mean = (rgb * wt[:, None]).sum(0) / wt.sum()
        q = (rgb - mean) * np.sqrt(wt)[:, None]
        axis = np.linalg.eigh(q.T @ q)[1][:, -1]
        vis = wt > .02 if (wt > .02).any() else wt > 0
        t = (rgb - mean) @ axis
        e0, e1 = mean + axis * t[vis].max(), mean + axis * t[vis].min()
        best = None
        for _ in range(3):
            c = [np.clip(np.rint(e / 255 * (31, 63, 31)), 0, (31, 63, 31)).astype(int) for e in (e0, e1)]
            v = [np.array([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (bl << 3) | (bl >> 2)], float) for r, g, bl in c]
            pal = np.array([v[0], v[1], (2 * v[0] + v[1]) / 3, (v[0] + 2 * v[1]) / 3])
            dist = ((rgb[:, None] - pal[None]) ** 2).sum(-1)
            idx = dist.argmin(1)
            err = (dist.min(1) * wt).sum()
            if best is None or err < best[0]:
                best = (err, [(r << 11) | (g << 5) | bl for r, g, bl in c], idx)
            k = np.array([1, 0, 2 / 3, 1 / 3])[idx]  # the best ends for these indices
            m = np.array([[(wt * k * k).sum(), (wt * k * (1 - k)).sum()], [(wt * k * (1 - k)).sum(), (wt * (1 - k) ** 2).sum()]])
            if abs(np.linalg.det(m)) < 1e-6:
                break
            e0, e1 = np.linalg.solve(m, np.array([(rgb * (wt * k)[:, None]).sum(0), (rgb * (wt * (1 - k))[:, None]).sum(0)]))
        _, ends, idx = best
        out.append(alpha + struct.pack("<HHI", ends[0], ends[1], sum(int(v) << (2 * i) for i, v in enumerate(idx))))
    return out


def tiled(x, y, pitch):  # XGAddress2DTiledOffset for blocks of 16 bytes
    macro = ((x >> 5) + (y >> 5) * (pitch >> 5)) << 11
    micro = ((x & 7) + ((y & 6) << 2)) << 4
    o = macro + ((micro & ~15) << 1) + (micro & 15) + ((y & 8) << 7) + ((y & 1) << 4)
    return ((o & ~511) << 3) + ((o & 448) << 2) + (o & 63) + ((y & 16) << 7) + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6)


def pack(a):
    h, w = a.shape[:2]
    pitch = max(w, 128) // 4
    size = max(16384, pitch * max(h, 128) // 4 * 16)
    out = bytearray(size)
    for i, block in enumerate(dxt5(a)):
        o = tiled(i % (w // 4), i // (w // 4), pitch)
        out[o:o + 16] = np.frombuffer(block, np.uint8).reshape(8, 2)[:, ::-1].tobytes()
    return bytes(out)


def drawn(w, h, used_w, used_h, draw):
    global SS
    SS = 16 if w <= 256 else 6
    c = Canvas(used_w, used_h)
    draw(c)
    a = c.done()
    # The last column and row go on to the texture's edge, as in the game's own, for the filter.
    return np.pad(a, ((0, h - used_h), (0, w - used_w), (0, 0)), mode="edge")


def main():
    p = argparse.ArgumentParser()
    p.add_argument("disc")
    p.add_argument("out")
    p.add_argument("--preview")
    args = p.parse_args()
    pictures = {}
    for key, name, w, h, uw, uh, draw in ART:
        pictures[int(key, 16)] = (name, drawn(w, h, uw, uh, draw))
    big = Big(os.path.join(args.disc, "data1.big"))
    for i, key in enumerate(TRICKS):
        pictures.setdefault(int(key, 16), ("trick %d" % (39 + i), trick(big, 39 + i)))
    entries, data = [], b""
    first = 16 + 40 * len(pictures)
    first += -first % 64
    for key in sorted(pictures):
        name, a = pictures[key]
        d = pack(a)
        entries.append(struct.pack("<QII24s", key, len(d), first + len(data), name.encode()))
        data += d
    head = struct.pack("<4sI8x", b"FSB1", len(entries)) + b"".join(entries)
    blob = head + b"\0" * (first - len(head)) + data
    if not os.path.isfile(args.out) or open(args.out, "rb").read() != blob:
        with open(args.out, "wb") as f:
            f.write(blob)
    print("%d pictures, %d bytes" % (len(entries), len(blob)))
    if args.preview:
        items = list(pictures.values())
        sheet, x, y, row = Image.new("RGB", (1500, 1500), (70, 70, 100)), 4, 4, 0
        d = ImageDraw.Draw(sheet)
        for name, a in items:
            k = 4 if a.shape[1] <= 64 else 2
            im = Image.fromarray(np.clip(np.rint(a), 0, 255).astype(np.uint8), "RGBA")
            im = im.resize((im.width * k, im.height * k), 0)
            if x + im.width > 1496:
                x, y, row = 4, y + row + 6, 0
            sheet.paste(im, (x, y + 12), im)
            d.text((x, y), name, fill="white")
            x, row = x + max(im.width, 90) + 8, max(row, im.height + 12)
        sheet.crop((0, 0, 1500, min(1500, y + row + 8))).save(args.preview)


if __name__ == "__main__":
    main()
