#!/usr/bin/env python3
"""Draw the shared brand mark, the PSX pads and the PSX memory card.

Every picture is built here from plain shapes. The script reads no image, so
the results hold no console logo, no product photo and no game art. Keep the
file names and sizes: the launcher lays the pictures out by them.

Usage: python tools/gen_launcher_art.py [output folder, default: assets]
Needs Pillow.
"""
import math
import struct
import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter

SS = 8  # draw at 8x, then reduce, for smooth edges

EDGE = (34, 38, 47)
BODY_TOP, BODY_BOTTOM = (146, 154, 170), (92, 99, 115)
DARK_TOP, DARK_BOTTOM = (62, 68, 81), (38, 42, 52)
KEY_TOP, KEY_BOTTOM = (54, 59, 71), (28, 31, 39)
ACCENT_TOP, ACCENT_BOTTOM = (126, 176, 240), (74, 122, 200)


class Canvas:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.image = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))

    def mask(self, *shapes):
        """Union of shapes. Each shape is a function that draws on a mask."""
        mask = Image.new("L", self.image.size, 0)
        for shape in shapes:
            shape(ImageDraw.Draw(mask))
        return mask

    def fill(self, mask, top, bottom):
        """Fill the mask with a gradient that spans the mask's own height."""
        box = mask.getbbox()
        if not box:
            return
        layer = Image.new("RGBA", self.image.size, (0, 0, 0, 0))
        draw = ImageDraw.Draw(layer)
        for y in range(box[1], box[3]):
            t = (y - box[1]) / max(1, box[3] - box[1] - 1)
            colour = tuple(round(a + (b - a) * t) for a, b in zip(top, bottom))
            draw.line([(box[0], y), (box[2], y)], fill=colour + (255,))
        layer.putalpha(mask)
        self.image.alpha_composite(layer)

    def save(self, path):
        # Reduce with premultiplied alpha, so no dark fringe appears at the edges.
        small = self.image.convert("RGBa").resize((self.w, self.h), Image.BOX).convert("RGBA")
        r, g, b, a = small.split()
        header = struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, self.w, self.h, 32, 0x28)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(header + Image.merge("RGBA", (b, g, r, a)).tobytes())


def soften(mask, r):
    """Round every corner of a mask, inner and outer."""
    # Reduce first: a blur this wide is slow at 8x.
    small = mask.resize((mask.width // 4, mask.height // 4), Image.BOX).filter(ImageFilter.GaussianBlur(r * SS / 4))
    return small.resize(mask.size, Image.BICUBIC).point(lambda v: 255 if v >= 128 else 0)


def circle(x, y, r):
    return lambda d: d.ellipse([(x - r) * SS, (y - r) * SS, (x + r) * SS, (y + r) * SS], fill=255)


def box(x0, y0, x1, y1, r=0):
    return lambda d: d.rounded_rectangle([x0 * SS, y0 * SS, x1 * SS, y1 * SS], r * SS, fill=255)


def polygon(*points):
    return lambda d: d.polygon([(x * SS, y * SS) for x, y in points], fill=255)


def taper(x0, y0, r0, x1, y1, r1):
    """A round-ended bar whose width changes from r0 to r1."""
    def draw(d):
        angle = math.atan2(y1 - y0, x1 - x0)
        side = math.acos(max(-1.0, min(1.0, (r0 - r1) / math.hypot(x1 - x0, y1 - y0))))
        points = []
        for x, y, r, sign in ((x0, y0, r0, 1), (x1, y1, r1, 1), (x1, y1, r1, -1), (x0, y0, r0, -1)):
            points.append(((x + r * math.cos(angle + sign * side)) * SS, (y + r * math.sin(angle + sign * side)) * SS))
        d.polygon(points, fill=255)
        circle(x0, y0, r0)(d)
        circle(x1, y1, r1)(d)
    return draw


def cross(x, y, arm, half, r):
    return (box(x - arm, y - half, x + arm, y + half, r), box(x - half, y - arm, x + half, y + arm, r))


def pad(w, h, sticks):
    """A generic two-grip pad. The version with sticks is the analog one."""
    c = Canvas(w, h)
    mid = w / 2

    def both(make):
        return make(-1), make(1)

    # Shoulder buttons, behind the body.
    shoulders = both(lambda s: box(mid + s * 104 - 34, 5, mid + s * 104 + 34, 44, 12))
    c.fill(c.mask(*shoulders), EDGE, EDGE)
    c.fill(c.mask(*both(lambda s: box(mid + s * 104 - 31.5, 7.5, mid + s * 104 + 31.5, 44, 10))), DARK_TOP, DARK_BOTTOM)

    def body(inset):
        return soften(c.mask(
            box(mid - 112, 22 + inset, mid + 112, (138 if sticks else 126) - inset),
            *both(lambda s: taper(mid + s * 112, 76, 54 - inset, mid + s * 138, 168, 27 - inset))), 7)

    c.fill(body(0), EDGE, EDGE)
    c.fill(body(2.5), (184, 191, 205), (74, 80, 95))
    c.fill(body(4.5), BODY_TOP, BODY_BOTTOM)

    # Direction cross on the left, four plain buttons on the right.
    left, right, row = mid - 110, mid + 110, 72
    c.fill(c.mask(*cross(left, row, 30, 12, 5)), EDGE, EDGE)
    c.fill(c.mask(*cross(left, row, 27.5, 9.5, 3.5)), KEY_TOP, KEY_BOTTOM)
    c.fill(c.mask(circle(left, row, 5)), (24, 27, 34), (44, 49, 60))
    spots = [(right, row - 22), (right + 22, row), (right, row + 22), (right - 22, row)]
    c.fill(c.mask(*(circle(x, y, 12.5) for x, y in spots)), EDGE, EDGE)
    for x, y in spots:
        c.fill(c.mask(circle(x, y, 10.3)), ACCENT_TOP, ACCENT_BOTTOM)

    # Two small middle buttons, without any label.
    middle = 54 if sticks else 74
    for s in (-1, 1):
        c.fill(c.mask(box(mid + s * 20 - 12, middle - 6, mid + s * 20 + 12, middle + 6, 6)), EDGE, EDGE)
        c.fill(c.mask(box(mid + s * 20 - 10, middle - 4, mid + s * 20 + 10, middle + 4, 4)), KEY_TOP, KEY_BOTTOM)

    if sticks:
        for s in (-1, 1):
            x, y = mid + s * 45, 105
            c.fill(c.mask(circle(x, y, 29)), EDGE, EDGE)
            c.fill(c.mask(circle(x, y, 26.5)), BODY_BOTTOM, BODY_TOP)
            c.fill(c.mask(circle(x, y, 22)), EDGE, EDGE)
            c.fill(c.mask(circle(x, y, 20)), (70, 76, 90), (34, 38, 47))
            c.fill(c.mask(circle(x, y, 13.5)), (36, 40, 50), (62, 68, 81))
    return c


def memory_card():
    """A plain card: a blank label, three grip lines and a row of contacts."""
    c = Canvas(148, 164)

    def outline(i):
        # One cut corner tells which way up the card goes.
        cut = c.mask(polygon((148, 0), (148, 30 + i), (118 - i, 0)))
        return ImageChops.subtract(c.mask(box(8 + i, 4 + i, 140 - i, 160 - i, 12 - i)), cut)

    c.fill(outline(0), EDGE, EDGE)
    c.fill(outline(2.5), (184, 191, 205), (74, 80, 95))
    c.fill(outline(4.5), BODY_TOP, BODY_BOTTOM)
    c.fill(c.mask(box(24, 40, 124, 102, 7)), EDGE, EDGE)
    c.fill(c.mask(box(26.5, 42.5, 121.5, 99.5, 5)), DARK_TOP, DARK_BOTTOM)
    c.fill(c.mask(box(26.5, 42.5, 121.5, 50, 4)), ACCENT_TOP, ACCENT_BOTTOM)
    for y in (17, 24, 31):
        c.fill(c.mask(box(38, y - 1.5, 104, y + 1.5, 1.5)), (74, 80, 95), (74, 80, 95))
    c.fill(c.mask(box(24, 116, 124, 146, 5)), EDGE, EDGE)
    for i in range(8):
        x = 29.5 + i * 11.4
        c.fill(c.mask(box(x, 121, x + 8.6, 141, 2)), (222, 196, 128), (160, 130, 66))
    return c


def brand_mark():
    """The shared header mark: a small pad in one colour, for every console."""
    c = Canvas(496, 355)
    body = soften(c.mask(
        box(116, 58, 380, 240),
        taper(116, 150, 92, 78, 270, 54), taper(380, 150, 92, 418, 270, 54)), 12)
    holes = c.mask(*cross(148, 148, 52, 18, 8), circle(318, 172, 24), circle(376, 124, 24))
    c.fill(ImageChops.subtract(body, holes), ACCENT_TOP, ACCENT_BOTTOM)
    return c


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "assets"
    brand_mark().save(out / "common/img/brand_mark.tga")
    pad(344, 200, sticks=True).save(out / "consoles/psx/img/pad_analog.tga")
    pad(346, 198, sticks=False).save(out / "consoles/psx/img/pad_digital.tga")
    memory_card().save(out / "consoles/psx/img/memcard.tga")


if __name__ == "__main__":
    main()
