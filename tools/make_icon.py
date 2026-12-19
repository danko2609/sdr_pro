#!/usr/bin/env python3
"""Draws the SDR Pro logo: assets/icon.png (100x100 RGBA) and assets/logo.svg. Needs Pillow."""
import math, os
from PIL import Image, ImageDraw

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
INK, AMBER, CREAM = (11, 16, 32, 255), (255, 176, 46, 255), (255, 241, 214, 255)
# The signal's trace in the waterfall: one row per colour, hot to cold.
ROWS = [(255, 122, 61), (214, 62, 92), (134, 42, 122), (66, 38, 110)]


def peak(x):  # the spectrum line: a carrier standing on a low noise floor
    return 55 - 37 * math.exp(-((x - 50) / 7.2) ** 2) - 9 * math.exp(-((x - 24) / 4.5) ** 2) \
        - 14 * math.exp(-((x - 77) / 4.5) ** 2)


xs = [14 + i * 0.5 for i in range(145)]
line = [(x, peak(x)) for x in xs]
bars = []  # x, y, w, h, colour
for i, col in enumerate(ROWS):
    y = 62 + i * 7
    for cx, w in ((24, 9 - i), (50, 22 - 3 * i), (77, 12 - i)):
        bars.append((cx - w / 2, y, w, 4.5, col))

S = 8
im = Image.new("RGBA", (100 * S, 100 * S), (0, 0, 0, 0))
d = ImageDraw.Draw(im)
d.rounded_rectangle((4 * S, 4 * S, 96 * S, 96 * S), 22 * S, fill=INK)
pts = [(x * S, y * S) for x, y in line]
d.line(pts, fill=AMBER, width=int(5.5 * S), joint="curve")
for p in (pts[0], pts[-1]):
    r = 2.75 * S
    d.ellipse((p[0] - r, p[1] - r, p[0] + r, p[1] + r), fill=AMBER)
for x, y, w, h, col in bars:
    d.rounded_rectangle((x * S, y * S, (x + w) * S, (y + h) * S), h * S / 2, fill=col + (255,))
im.resize((100, 100), Image.LANCZOS).save(os.path.join(ROOT, "assets/icon.png"))

hexa = lambda c: "#%02X%02X%02X" % tuple(c[:3])
svg = ['<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100" viewBox="0 0 100 100">',
       f'<rect x="4" y="4" width="92" height="92" rx="22" fill="{hexa(INK)}"/>',
       '<path d="M' + " L".join(f"{x:.1f} {y:.2f}" for x, y in line) +
       f'" fill="none" stroke="{hexa(AMBER)}" stroke-width="5.5" stroke-linecap="round" stroke-linejoin="round"/>']
svg += [f'<rect x="{x:.1f}" y="{y:.1f}" width="{w:.1f}" height="{h}" rx="{h/2}" fill="{hexa(c)}"/>' for x, y, w, h, c in bars]
open(os.path.join(ROOT, "assets/logo.svg"), "w").write("\n".join(svg + ["</svg>", ""]))
