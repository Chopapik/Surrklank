#!/usr/bin/env python3
"""Write the detailed VRML 3D model of the DRV8833 breakout (hardware/lib/3d/drv8833-module.wrl).

The model copies the common black 18.3 x 15.8 mm "DRV8833 2-channel" breakout
(HTSSOP-16 chip, 1206 LED, 472/473 resistors, two 0805 ceramics, a 106C
tantalum, J1 sleep jumper and the pin labels on the bottom). Positions were
measured from the seller's top and bottom photos, scaled by the 2.54 mm pin
pitch (about 32.5 px/mm), so parts sit within about 0.3 mm of the real board.

Stack (z up from the host board): 2.5 mm black header plastic, the 1.6 mm
module PCB from z 2.5 to 4.1, pins soldered on top. Pins go 3 mm into the host
board, like KiCad's own pin-header models.

Axes: model X is footprint X, model Y is footprint -Y (KiCad flips Y for 3D),
values in millimetres; the footprint's `(scale 0.3937)` converts them, because
KiCad reads VRML in 0.1-inch units. Pin 1 (EEP) is at the footprint origin.
VRML instead of STEP, because no CAD kernel is needed to write it; KiCad's 3D
viewer and `kicad-cli pcb render` show it, but `pcb export step` skips it.
"""
import math
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "lib" / "3d" / "drv8833-module.wrl"

PITCH, ROW = 2.54, 15.24
BX0, BX1, BY0, BY1 = -1.53, 16.77, -1.55, 14.25      # module PCB outline
ZB, ZT = 2.5, 4.1                                      # module PCB bottom and top
SILK_H = 0.02

# name: (diffuse rgb, specular rgb, shininess, transparency)
MATERIALS = {
    "pcb": ((0.035, 0.035, 0.04), (0.25, 0.25, 0.27), 0.35, 0),
    "trace": ((0.075, 0.075, 0.085), (0.4, 0.4, 0.42), 0.5, 0),
    "silk": ((0.93, 0.93, 0.92), (0.1, 0.1, 0.1), 0.1, 0),
    "tin": ((0.78, 0.78, 0.8), (0.95, 0.95, 0.95), 0.8, 0),
    "hole": ((0.25, 0.25, 0.27), (0.3, 0.3, 0.3), 0.3, 0),
    "plastic": ((0.06, 0.06, 0.065), (0.2, 0.2, 0.2), 0.2, 0),
    "chip": ((0.07, 0.07, 0.075), (0.15, 0.15, 0.15), 0.15, 0),
    "laser": ((0.38, 0.38, 0.38), (0.1, 0.1, 0.1), 0.1, 0),
    "ceramic": ((0.58, 0.44, 0.31), (0.2, 0.18, 0.15), 0.2, 0),
    "resistor": ((0.05, 0.05, 0.05), (0.2, 0.2, 0.2), 0.2, 0),
    "res_side": ((0.85, 0.85, 0.82), (0.1, 0.1, 0.1), 0.1, 0),
    "tantalum": ((0.92, 0.58, 0.12), (0.4, 0.3, 0.15), 0.35, 0),
    "tant_mark": ((0.42, 0.2, 0.05), (0.1, 0.1, 0.1), 0.1, 0),
    "led_body": ((0.96, 0.96, 0.94), (0.3, 0.3, 0.3), 0.3, 0),
    "led_lens": ((0.92, 0.98, 0.95), (0.8, 0.8, 0.8), 0.9, 0.35),
    "led_green": ((0.1, 0.75, 0.45), (0.3, 0.3, 0.3), 0.3, 0),
}
mesh = {name: ([], []) for name in MATERIALS}   # name -> (points, faces)


# ---------------------------------------------------------------- primitives
def _ccw(poly):
    """Polygon in footprint coords -> model coords (y flipped), counter-clockwise."""
    pts = [(x, -y) for x, y in poly]
    area = sum(pts[i][0] * pts[i - 1][1] - pts[i - 1][0] * pts[i][1] for i in range(len(pts)))
    return pts if area < 0 else pts[::-1]


def _add(mat, points, faces):
    pts, fs = mesh[mat]
    base = len(pts)
    pts.extend(points)
    fs.extend([i + base for i in f] for f in faces)


def prism(mat, poly, z0, z1, poly_top=None):
    """Convex polygon extruded from z0 to z1 (poly_top: other outline on top, same count)."""
    lo = _ccw(poly)
    hi = _ccw(poly_top) if poly_top else lo
    n = len(lo)
    points = [(x, y, z0) for x, y in lo] + [(x, y, z1) for x, y in hi]
    faces = [[i, (i + 1) % n, n + (i + 1) % n, n + i] for i in range(n)]
    faces += [list(range(n, 2 * n)), list(range(n - 1, -1, -1))]
    _add(mat, points, faces)


def box(mat, x0, y0, x1, y1, z0, z1):
    prism(mat, [(x0, y0), (x1, y0), (x1, y1), (x0, y1)], z0, z1)


def ngon(cx, cy, r, n=20, phase=0.0):
    return [(cx + r * math.cos(phase + 2 * math.pi * k / n),
             cy + r * math.sin(phase + 2 * math.pi * k / n)) for k in range(n)]


def octagon(cx, cy, w, c):
    """Octagon w wide (flat to flat) with corners cut by c."""
    h = w / 2
    return [(cx - h + c, cy - h), (cx + h - c, cy - h), (cx + h, cy - h + c), (cx + h, cy + h - c),
            (cx + h - c, cy + h), (cx - h + c, cy + h), (cx - h, cy + h - c), (cx - h, cy - h + c)]


def strip(mat, a, b, w, z0, z1):
    """Straight line from a to b, w wide, with square caps."""
    (x0, y0), (x1, y1) = a, b
    length = math.hypot(x1 - x0, y1 - y0) or 1e-6
    ux, uy = (x1 - x0) / length, (y1 - y0) / length
    nx, ny, e = -uy * w / 2, ux * w / 2, w / 2
    x0, y0, x1, y1 = x0 - ux * e, y0 - uy * e, x1 + ux * e, y1 + uy * e
    prism(mat, [(x0 + nx, y0 + ny), (x1 + nx, y1 + ny), (x1 - nx, y1 - ny), (x0 - nx, y0 - ny)], z0, z1)


def polyline(mat, pts, w, z0, z1, closed=False):
    seq = pts + [pts[0]] if closed else pts
    for a, b in zip(seq, seq[1:]):
        strip(mat, a, b, w, z0, z1)


# ---------------------------------------------------------------- stroke font
# Glyphs on a 4 x 6 grid, y up, baseline 0; lowercase x-height 4.
GLYPHS = {
    "0": [[(1, 0), (3, 0), (4, 1), (4, 5), (3, 6), (1, 6), (0, 5), (0, 1), (1, 0)]],
    "1": [[(1, 5), (2, 6), (2, 0)], [(1, 0), (3, 0)]],
    "2": [[(0, 5), (1, 6), (3, 6), (4, 5), (4, 4), (0, 0), (4, 0)]],
    "3": [[(0, 5), (1, 6), (3, 6), (4, 5), (4, 4), (3, 3), (1.5, 3)],
          [(3, 3), (4, 2), (4, 1), (3, 0), (1, 0), (0, 1)]],
    "4": [[(3, 0), (3, 6), (0, 2), (4, 2)]],
    "6": [[(3.5, 6), (1, 6), (0, 5), (0, 1), (1, 0), (3, 0), (4, 1), (4, 2), (3, 3), (0, 3)]],
    "7": [[(0, 6), (4, 6), (1.5, 0)]],
    "8": [[(1, 3), (0, 4), (0, 5), (1, 6), (3, 6), (4, 5), (4, 4), (3, 3), (1, 3),
           (0, 2), (0, 1), (1, 0), (3, 0), (4, 1), (4, 2), (3, 3)]],
    "A": [[(0, 0), (0, 4), (2, 6), (4, 4), (4, 0)], [(0, 3), (4, 3)]],
    "C": [[(4, 5), (3, 6), (1, 6), (0, 5), (0, 1), (1, 0), (3, 0), (4, 1)]],
    "D": [[(0, 0), (0, 6), (2.5, 6), (4, 4.5), (4, 1.5), (2.5, 0), (0, 0)]],
    "E": [[(4, 6), (0, 6), (0, 0), (4, 0)], [(0, 3), (3, 3)]],
    "G": [[(4, 5), (3, 6), (1, 6), (0, 5), (0, 1), (1, 0), (3, 0), (4, 1), (4, 3), (2, 3)]],
    "I": [[(1, 0), (3, 0)], [(2, 0), (2, 6)], [(1, 6), (3, 6)]],
    "J": [[(1, 6), (4, 6)], [(3, 6), (3, 1), (2, 0), (1, 0), (0, 1)]],
    "K": [[(0, 0), (0, 6)], [(4, 6), (0, 2)], [(1.3, 3.3), (4, 0)]],
    "L": [[(0, 6), (0, 0), (4, 0)]],
    "N": [[(0, 0), (0, 6), (4, 0), (4, 6)]],
    "O": [[(1, 0), (3, 0), (4, 1), (4, 5), (3, 6), (1, 6), (0, 5), (0, 1), (1, 0)]],
    "P": [[(0, 0), (0, 6), (3, 6), (4, 5), (4, 4), (3, 3), (0, 3)]],
    "R": [[(0, 0), (0, 6), (3, 6), (4, 5), (4, 4), (3, 3), (0, 3)], [(2, 3), (4, 0)]],
    "T": [[(0, 6), (4, 6)], [(2, 6), (2, 0)]],
    "U": [[(0, 6), (0, 1), (1, 0), (3, 0), (4, 1), (4, 6)]],
    "V": [[(0, 6), (2, 0), (4, 6)]],
    "+": [[(0, 3), (4, 3)], [(2, 1), (2, 5)]],
    "e": [[(0, 2), (4, 2), (4, 3), (3, 4), (1, 4), (0, 3), (0, 1), (1, 0), (3.5, 0)]],
    "l": [[(2, 6), (2, 0)]],
    "n": [[(0, 0), (0, 4)], [(0, 3), (1, 4), (3, 4), (4, 3), (4, 0)]],
    "p": [[(0, -2), (0, 4)], [(0, 3), (1, 4), (3, 4), (4, 3), (4, 1), (3, 0), (1, 0), (0, 1)]],
    "s": [[(4, 3.5), (3, 4), (1, 4), (0, 3.2), (1, 2), (3, 2), (4, 0.8), (3, 0), (1, 0), (0, 0.5)]],
    " ": [],
}
ADVANCE = 5.6


def text(mat, s, x, y, h, *, w=None, rot=0, align="center", side="top", z=ZT, sx=1.0):
    """Stroke text, cap height h, centred vertically on (x, y).

    sx narrows the letters. rot is counter-clockwise in degrees as seen by the reader. side "bottom"
    takes (x, y) in the bottom-view frame (board flipped over its vertical
    axis, IN column on the left at x 0) and mirrors it onto the footprint.
    """
    k = h / 6
    w = w or h * 0.15
    width = (len(s) * ADVANCE - (ADVANCE - 4)) * k * sx
    dx = {"left": 0, "center": -width / 2, "right": -width}[align]
    c, sn = math.cos(math.radians(rot)), math.sin(math.radians(rot))
    z0, z1 = (z, z + SILK_H) if side == "top" else (ZB - SILK_H, ZB)

    def place(u, v):
        lx, ly = dx + u * k * sx, v * k - h / 2
        px, py = x + lx * c - ly * sn, y - (lx * sn + ly * c)
        return (ROW - px, py) if side == "bottom" else (px, py)

    for i, ch in enumerate(s):
        for line in GLYPHS[ch]:
            pts = [place(i * ADVANCE + u, v) for u, v in line]
            polyline(mat, pts, w, z0, z1)


def silk_rect(x0, y0, x1, y1, w=0.15, side="top"):
    z0, z1 = (ZT, ZT + SILK_H) if side == "top" else (ZB - SILK_H, ZB)
    if side == "bottom":
        x0, x1 = ROW - x1, ROW - x0
    polyline("silk", [(x0, y0), (x1, y0), (x1, y1), (x0, y1)], w, z0, z1, closed=True)


def disc(mat, cx, cy, r, z0, z1, n=20):
    prism(mat, ngon(cx, cy, r, n), z0, z1)


# ---------------------------------------------------------------- parts
def chip_smd(x, y, length, width, height, along_x, body, end, end_len, z=ZT):
    """Two-terminal SMD part (resistor, capacitor): body plus tinned ends."""
    hl, hw = length / 2, width / 2
    if along_x:
        box(body, x - hl + end_len, y - hw, x + hl - end_len, y + hw, z, z + height)
        box(end, x - hl, y - hw, x - hl + end_len, y + hw, z, z + height)
        box(end, x + hl - end_len, y - hw, x + hl, y + hw, z, z + height)
        box("tin", x - hl - 0.15, y - hw, x - hl + end_len, y + hw, z, z + 0.04)  # pad
        box("tin", x + hl - end_len, y - hw, x + hl + 0.15, y + hw, z, z + 0.04)
    else:
        box(body, x - hw, y - hl + end_len, x + hw, y + hl - end_len, z, z + height)
        box(end, x - hw, y - hl, x + hw, y - hl + end_len, z, z + height)
        box(end, x - hw, y + hl - end_len, x + hw, y + hl, z, z + height)
        box("tin", x - hw, y - hl - 0.15, x + hw, y - hl + end_len, z, z + 0.04)
        box("tin", x - hw, y + hl - end_len, x + hw, y + hl + 0.15, z, z + 0.04)
    return z + height


def build():
    # Module PCB.
    box("pcb", BX0, BY0, BX1, BY1, ZB, ZT)

    # Pins, header plastic, pads, solder and the octagon silk around each pad.
    for col in (0.0, ROW):
        for row in range(6):
            x, y = col, row * PITCH
            prism("plastic", octagon(x, y, 2.5, 0.35), 0.0, ZB)
            h = 0.32
            sq = [(x - h, y - h), (x + h, y - h), (x + h, y + h), (x - h, y + h)]
            prism("tin", sq, -3.0, 5.4)
            prism("tin", sq, 5.4, 5.7, poly_top=[(x - .08, y - .08), (x + .08, y - .08),
                                                  (x + .08, y + .08), (x - .08, y + .08)])
            prism("tin", [(x - .08, y - .08), (x + .08, y - .08), (x + .08, y + .08),
                          (x - .08, y + .08)], -3.3, -3.0, poly_top=sq)
            disc("tin", x, y, 0.95, ZT, ZT + 0.035, 24)                   # top pad
            prism("tin", ngon(x, y, 0.8, 24), ZT + 0.035, ZT + 0.55,
                  poly_top=ngon(x, y, 0.36, 24))                           # solder fillet
            disc("tin", x, y, 0.95, ZB - 0.035, ZB, 24)                   # bottom pad
            for z0, z1 in ((ZT, ZT + SILK_H), (ZB - SILK_H, ZB)):
                polyline("silk", octagon(x, y, 2.42, 0.55), 0.13, z0, z1, closed=True)

    # Copper traces under the mask (slightly glossy), chip pins 1-8 to the left column.
    cx, cy = 6.32, 5.85                                   # DRV8833 HTSSOP-16 centre
    lead_y = [cy - 2.275 + 0.65 * i for i in range(8)]
    to_pad = {0: 0, 1: 1, 3: 2, 4: 3, 6: 4, 7: 5}         # lead index -> pad row
    for lead, row in to_pad.items():
        ly, py = lead_y[lead], row * PITCH
        polyline("trace", [(cx - 3.0, ly), (2.4, ly), (1.2, py + (0.6 if py < ly else -0.6)),
                           (0.9, py)], 0.3, ZT, ZT + 0.012)
    polyline("trace", [(cx + 3.0, lead_y[3]), (9.6, lead_y[3]), (11.0, 5.2), (11.7, 5.6)],
             0.4, ZT, ZT + 0.012)
    polyline("trace", [(11.72, 7.2), (12.6, 7.62), (14.2, 7.62)], 0.5, ZT, ZT + 0.012)
    polyline("trace", [(11.72, 2.2), (12.6, 2.9), (13.6, 5.08), (14.2, 5.08)], 0.4, ZT, ZT + 0.012)

    # DRV8833 HTSSOP-16 (4.4 x 5.0 body, 0.65 mm pitch gull-wing leads, 6.4 mm span).
    for ly in lead_y:
        for s in (-1, 1):
            box("tin", cx + s * 2.2, ly - 0.125, cx + s * 2.75, ly + 0.125, ZT + 0.12, ZT + 0.32)
            box("tin", cx + s * 2.65, ly - 0.125, cx + s * 2.8, ly + 0.125, ZT, ZT + 0.32)
            x0, x1 = sorted((cx + s * 2.7, cx + s * 3.2))
            box("tin", x0, ly - 0.125, x1, ly + 0.125, ZT, ZT + 0.06)
    top = ZT + 1.1
    prism("chip", [(cx - 2.2, cy - 2.5), (cx + 2.2, cy - 2.5), (cx + 2.2, cy + 2.5), (cx - 2.2, cy + 2.5)],
          ZT + 0.1, top - 0.1,
          poly_top=[(cx - 2.12, cy - 2.42), (cx + 2.12, cy - 2.42), (cx + 2.12, cy + 2.42), (cx - 2.12, cy + 2.42)])
    box("chip", cx - 2.12, cy - 2.42, cx + 2.12, cy + 2.42, top - 0.1, top)
    disc("hole", cx - 1.6, cy + 1.95, 0.22, top, top + 0.005, 16)          # pin-1 dimple
    for s, ly in (("DRV8833", 4.31), ("TI 78K", 5.48), ("A0EJ", 6.46)):    # laser marking, 180 deg
        text_on("laser", s, cx, ly, 0.45, 180, top)
    text("silk", "DRV8833", 6.23, 8.8, 0.72)

    # 472 resistor (0805, vertical) and the two 0805 ceramics on the right.
    zt = chip_smd(2.73, 1.08, 2.0, 1.25, 0.45, False, "resistor", "tin", 0.35)
    box("res_side", 2.73 - 0.63, 1.08 - 0.65, 2.73 - 0.6, 1.08 + 0.65, ZT, zt)
    text_on("silk", "472", 2.73, 1.08, 0.42, -90, zt)
    chip_smd(11.72, 1.38, 2.0, 1.25, 0.85, False, "ceramic", "tin", 0.4)
    chip_smd(11.72, 6.37, 2.0, 1.25, 0.85, False, "ceramic", "tin", 0.4)

    # 473 resistor (0805, horizontal) with its silk frame.
    zt = chip_smd(9.26, 10.55, 2.0, 1.25, 0.45, True, "resistor", "tin", 0.35)
    text_on("silk", "473", 9.26, 10.55, 0.42, 0, zt)
    silk_rect(7.88, 9.85, 10.64, 11.3)

    # Power LED (1206) with its silk frame and the green chip under the lens.
    lx, ly = 7.18, 0.55
    box("tin", lx - 1.6, ly - 0.75, lx - 1.05, ly + 0.75, ZT, ZT + 0.45)
    box("tin", lx + 1.05, ly - 0.75, lx + 1.6, ly + 0.75, ZT, ZT + 0.45)
    box("led_body", lx - 1.05, ly - 0.75, lx + 1.05, ly + 0.75, ZT, ZT + 0.35)
    box("led_green", lx - 0.75, ly + 0.15, lx - 0.35, ly + 0.55, ZT + 0.35, ZT + 0.4)
    box("led_lens", lx - 1.0, ly - 0.7, lx + 1.0, ly + 0.7, ZT + 0.35, ZT + 0.7)
    silk_rect(4.88, -0.22, 9.42, 1.32)
    box("silk", 4.8, -0.22, 5.05, 1.32, ZT, ZT + SILK_H)                    # cathode bar

    # 10 uF tantalum (case A, "106C") with its silk frame.
    tx, ty = 4.88, 12.0
    prism("tantalum", [(tx - 1.6, ty - 0.85), (tx + 1.6, ty - 0.85), (tx + 1.6, ty + 0.85), (tx - 1.6, ty + 0.85)],
          ZT + 0.1, ZT + 1.6,
          poly_top=[(tx - 1.45, ty - 0.72), (tx + 1.45, ty - 0.72), (tx + 1.45, ty + 0.72), (tx - 1.45, ty + 0.72)])
    for s in (-1, 1):
        x0, x1 = sorted((tx + s * 1.6, tx + s * 1.95))
        box("tin", x0, ty - 0.6, x1, ty + 0.6, ZT, ZT + 0.9)
        box("tin", min(tx + s * 1.3, tx + s * 1.95), ty - 0.6, max(tx + s * 1.3, tx + s * 1.95), ty + 0.6,
            ZT, ZT + 0.1)
    text_on("tant_mark", "27N", tx, ty - 0.35, 0.42, 180, ZT + 1.6)
    text_on("tant_mark", "+106C", tx, ty + 0.35, 0.42, 180, ZT + 1.6)
    silk_rect(2.45, 10.86, 7.64, 13.45)

    # Tented vias.
    for vx, vy in ((10.0, -1.15), (11.0, -1.15), (2.3, 3.1), (10.8, 4.75), (10.8, 8.3),
                   (6.0, 9.8), (13.1, 9.3), (2.2, 13.75), (8.8, 12.6), (9.7, 3.0)):
        disc("hole", vx, vy, 0.18, ZT, ZT + 0.015, 12)
        disc("hole", vx, vy, 0.18, ZB - 0.015, ZB, 12)

    # Bottom side: labels, J1 sleep jumper. Coordinates in the bottom-view photo frame.
    for row, name in enumerate(("IN4", "IN3", "GND", "VCC", "IN2", "IN1")):
        text("silk", name, 1.45, row * PITCH, 1.0, align="left", side="bottom")
    for row, name in enumerate(("EEP", "OUT1", "OUT2", "OUT3", "OUT4")):
        text("silk", name, 13.73, row * PITCH, 1.0, align="right", side="bottom")
    text("silk", "ULT", 13.6, 12.9, 1.0, align="right", side="bottom")
    text("silk", "DRV8833", 7.48, 12.55, 1.1, side="bottom", sx=0.9)
    text("silk", "J1", 7.12, 0.15, 0.9, side="bottom")
    text("silk", "en", 6.13, 1.45, 1.1, side="bottom", sx=0.75)
    text("silk", "sleep", 6.13, 2.75, 1.1, side="bottom", sx=0.68)
    silk_rect(8.09, -0.52, 10.35, 0.62, w=0.12, side="bottom")
    for bx in (8.66, 9.78):                                                 # open solder jumper pads
        fx = ROW - bx
        box("tin", fx - 0.33, -0.42, fx + 0.33, 0.42, ZB - 0.035, ZB)
    strip("silk", (ROW - 8.39, 1.7), (ROW - 10.2, 1.7), 0.15, ZB - SILK_H, ZB)
    for bx, by in ((8.39, 1.7), (10.2, 1.7), (8.39, 2.99), (10.05, 2.99)):
        disc("silk", ROW - bx, by, 0.2, ZB - SILK_H, ZB, 12)


def text_on(mat, s, x, y, h, rot, z):
    """Top-side text printed on a part's top face at height z."""
    text(mat, s, x, y, h, rot=rot, z=z)


def write():
    out = ["#VRML V2.0 utf8\n# DRV8833 breakout, generated by hardware/tools/gen_drv8833_model.py\n"]
    for name, (pts, faces) in mesh.items():
        if not faces:
            continue
        (r, g, b), (sr, sg, sb), shin, tr = MATERIALS[name]
        coords = ",\n".join(f"{x:.4f} {y:.4f} {z:.4f}" for x, y, z in pts)
        index = ",\n".join(",".join(map(str, f)) + ",-1" for f in faces)
        out.append(
            f"Shape {{ # {name}\n"
            f"  appearance Appearance {{ material Material {{ diffuseColor {r} {g} {b} "
            f"specularColor {sr} {sg} {sb} shininess {shin} transparency {tr} }} }}\n"
            f"  geometry IndexedFaceSet {{ creaseAngle 0.5 solid TRUE\n"
            f"    coord Coordinate {{ point [\n{coords}\n] }}\n"
            f"    coordIndex [\n{index}\n] }}\n}}\n")
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text("".join(out))
    print("wrote", OUT, sum(len(f) for _, f in mesh.values()), "faces")


build()
write()
