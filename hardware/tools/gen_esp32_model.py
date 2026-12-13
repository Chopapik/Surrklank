#!/usr/bin/env python3
"""Write the detailed VRML 3D model of the 38-pin ESP32 dev board (hardware/lib/3d/esp32-devkitc-38.wrl).

The model copies the purchased black board: ESP32-WROOM-32 with the white
"ESP-32" shield print, CP2102 USB-UART, AMS1117 regulator, micro-USB pads (the
connector itself is KiCad's official Molex 47346 model, see USB_AT), BOOT
and RST buttons, the passives with their silk frames, mounting holes and the
pin labels. Positions were measured from the user's two top photos (the
straight-down one for geometry, the other for markings), scaled by the
2.54 mm pin pitch, so parts sit within about 0.5 mm; the photos were not
taken square to the board, so this is not a caliper measurement. The bottom
side has only the pads.

Stack (z up from the host board): the two official 8.5 mm 1x19 female
sockets (attached as separate models), the dev board's 2.5 mm male header
plastic on top of them, then its 1.6 mm PCB from z 11.0 to 12.6.

Axes as in the footprint ESP32_DevKitC_38_W24.85mm: pin 1 (3V3) at the
origin, antenna end at -y, USB end at +y; values in mm, the footprint's
`(scale 0.3937)` converts them, because KiCad reads VRML in 0.1-inch units.
VRML instead of STEP, because no CAD kernel is needed to write it.
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from vrml3d import Mesh, ngon, octagon, stadium, text as vtext  # noqa: E402

OUT = Path(__file__).resolve().parent.parent / "lib" / "3d" / "esp32-devkitc-38.wrl"

PITCH, COL = 2.54, 24.85
BX0, BX1, BY0, BY1 = -1.25, 26.1, -4.66, 49.47        # dev board PCB outline
HOLES = [(1.0, -2.2), (23.85, -2.2), (1.0, 47.9), (23.85, 47.9)]
HOLE_R, CELL = 1.05, 1.5
ZS = 8.5                                               # top of the female sockets
ZB, ZT = 11.0, 12.6                                    # dev board PCB bottom and top
SILK = (ZT, ZT + 0.02)

LEFT = ["3V3", "EN", "SP", "SN", "G34", "G35", "G32", "G33", "G25", "G26", "G27", "G14",
        "G12", "GND", "G13", "SD2", "SD3", "CMD", "V5"]
RIGHT = ["GND", "G23", "G22", "TXD", "RXD", "G21", "GND", "G19", "G18", "G5", "G17", "G16",
         "G4", "G0", "G2", "G15", "SD1", "SD0", "CLK"]

MATERIALS = {
    "pcb": ((0.035, 0.035, 0.04), (0.25, 0.25, 0.27), 0.35, 0),
    "trace": ((0.075, 0.075, 0.085), (0.4, 0.4, 0.42), 0.5, 0),
    "silk": ((0.93, 0.93, 0.92), (0.1, 0.1, 0.1), 0.1, 0),
    "tin": ((0.78, 0.78, 0.8), (0.95, 0.95, 0.95), 0.8, 0),
    "gold": ((0.85, 0.68, 0.32), (0.9, 0.8, 0.5), 0.7, 0),
    "hole": ((0.22, 0.22, 0.23), (0.2, 0.2, 0.2), 0.2, 0),
    "plastic": ((0.06, 0.06, 0.065), (0.2, 0.2, 0.2), 0.2, 0),
    "chip": ((0.07, 0.07, 0.075), (0.15, 0.15, 0.15), 0.15, 0),
    "laser": ((0.42, 0.42, 0.42), (0.1, 0.1, 0.1), 0.1, 0),
    "ceramic": ((0.6, 0.47, 0.32), (0.2, 0.18, 0.15), 0.2, 0),
    "resistor": ((0.05, 0.05, 0.05), (0.2, 0.2, 0.2), 0.2, 0),
    "led_body": ((0.95, 0.95, 0.9), (0.4, 0.4, 0.4), 0.4, 0),
    "shield": ((0.1, 0.1, 0.11), (0.35, 0.35, 0.35), 0.4, 0),
    "dimple": ((0.03, 0.03, 0.03), (0.1, 0.1, 0.1), 0.1, 0),
    "metal": ((0.8, 0.8, 0.82), (0.95, 0.95, 0.95), 0.85, 0),
    "polymer": ((0.27, 0.22, 0.36), (0.3, 0.28, 0.35), 0.3, 0),
    "polymer_mark": ((0.72, 0.7, 0.75), (0.1, 0.1, 0.1), 0.1, 0),
    "blue": ((0.5, 0.7, 0.95), (0.2, 0.2, 0.2), 0.2, 0),
}
M = Mesh(MATERIALS)
prism, box, strip, polyline, disc = M.prism, M.box, M.strip, M.polyline, M.disc


def text(mat, s, x, y, h, z=ZT, **kw):
    vtext(M, mat, s, x, y, h, z, z + 0.02, **kw)


def silk_rect(x0, y0, x1, y1, w=0.15):
    polyline("silk", [(x0, y0), (x1, y0), (x1, y1), (x0, y1)], w, *SILK, closed=True)


def two_pin(x, y, length, width, height, along_x, body, end_len, end="tin", pad=0.15):
    """Two-terminal SMD part (0603 resistor or capacitor, LED): body, tinned ends, pads."""
    hl, hw = length / 2, width / 2
    if along_x:
        box(body, x - hl + end_len, y - hw, x + hl - end_len, y + hw, ZT, ZT + height)
        for s in (-1, 1):
            box(end, x + s * hl, y - hw, x + s * (hl - end_len), y + hw, ZT, ZT + height)
            box("tin", x + s * (hl + pad), y - hw, x + s * (hl - end_len), y + hw, ZT, ZT + 0.04)
    else:
        box(body, x - hw, y - hl + end_len, x + hw, y + hl - end_len, ZT, ZT + height)
        for s in (-1, 1):
            box(end, x - hw, y + s * hl, x + hw, y + s * (hl - end_len), ZT, ZT + height)
            box("tin", x - hw, y + s * (hl + pad), x + hw, y + s * (hl - end_len), ZT, ZT + 0.04)
    return ZT + height


def board():
    """PCB with four round mounting holes: plain boxes plus a holed square cell per hole."""
    cy0, cy1 = HOLES[0][1] - CELL, HOLES[0][1] + CELL
    cy2, cy3 = HOLES[2][1] - CELL, HOLES[2][1] + CELL
    cx = [HOLES[0][0] - CELL, HOLES[0][0] + CELL, HOLES[1][0] - CELL, HOLES[1][0] + CELL]
    box("pcb", BX0, BY0, BX1, cy0, ZB, ZT)
    box("pcb", BX0, cy1, BX1, cy2, ZB, ZT)
    box("pcb", BX0, cy3, BX1, BY1, ZB, ZT)
    for y0, y1 in ((cy0, cy1), (cy2, cy3)):
        box("pcb", BX0, y0, cx[0], y1, ZB, ZT)
        box("pcb", cx[1], y0, cx[2], y1, ZB, ZT)
        box("pcb", cx[3], y0, BX1, y1, ZB, ZT)
    for hx, hy in HOLES:
        M.holed_square("pcb", hx, hy, CELL, HOLE_R, ZB, ZT, wall="hole")
        polyline("hole", ngon(hx, hy, HOLE_R + 0.2, 32), 0.4, ZT, ZT + 0.015, closed=True)


def header_pins():
    for col, labels, lx in ((0.0, LEFT, 2.1), (COL, RIGHT, COL - 2.1)):
        for i, name in enumerate(labels):
            x, y = col, i * PITCH
            prism("plastic", octagon(x, y, 2.5, 0.35), ZS, ZB)
            h, t = 0.32, 0.08
            sq = [(x - h, y - h), (x + h, y - h), (x + h, y + h), (x - h, y + h)]
            tip = [(x - t, y - t), (x + t, y - t), (x + t, y + t), (x - t, y + t)]
            prism("tin", sq, ZS - 6.0, ZT + 1.2)
            prism("tin", sq, ZT + 1.2, ZT + 1.5, poly_top=tip)
            if col == COL and i == 0:                                   # square pad: GND
                box("tin", x - 0.85, y - 0.85, x + 0.85, y + 0.85, ZT, ZT + 0.035)
            else:
                disc("tin", x, y, 0.9, ZT, ZT + 0.035, 24)
            prism("tin", ngon(x, y, 0.78, 24), ZT + 0.035, ZT + 0.55, poly_top=ngon(x, y, 0.36, 24))
            disc("tin", x, y, 0.9, ZB - 0.035, ZB, 24)
            text("silk", name, lx, y, 0.9, rot=90, sx=0.7, w=0.15)


def wroom():
    """ESP32-WROOM-32: 18 x 25.5 mm module, 0.8 mm PCB, shield to 3.1 mm."""
    x0, x1, y0, y1 = 3.425, 21.425, -3.9, 21.6
    zm = ZT + 0.8
    box("pcb", x0, y0, x1, y1, ZT, zm)
    sx0, sx1, sy0, sy1, zs = 4.0, 20.85, 2.4, 21.2, ZT + 3.1
    prism("shield", [(sx0, sy0), (sx1, sy0), (sx1, sy1), (sx0, sy1)], zm, zs,
          poly_top=[(sx0 + .15, sy0 + .15), (sx1 - .15, sy0 + .15), (sx1 - .15, sy1 - .15), (sx0 + .15, sy1 - .15)])
    # Castellated pads: gold on the module edge, solder on the carrier pad.
    for k in range(14):
        y = 3.6 + 1.27 * k
        for s, edge in ((1, x0), (-1, x1)):
            box("gold", edge, y - 0.45, edge + s * 0.5, y + 0.45, zm, zm + 0.01)
            box("gold", edge, y - 0.45, edge - s * 0.04, y + 0.45, ZT, zm)
            prism("tin", [(edge, y - 0.45), (edge - s * 0.7, y - 0.45), (edge - s * 0.7, y + 0.45), (edge, y + 0.45)],
                  ZT, ZT + 0.12)
    for k in range(10):
        x = 12.425 + (k - 4.5) * 1.27
        box("gold", x - 0.45, y1, x + 0.45, y1 - 0.5, zm, zm + 0.01)
        box("gold", x - 0.45, y1, x + 0.45, y1 + 0.04, ZT, zm)
        box("tin", x - 0.45, y1, x + 0.45, y1 + 0.7, ZT, ZT + 0.12)
    # PCB antenna meander under the mask, and two test pads by the shield.
    z = (zm, zm + 0.012)
    teeth = [(4.8, 1.8), (4.8, -3.3), (6.4, -3.3)]
    x = 6.4
    while x < 18.0:
        teeth += [(x, -0.9), (x + 1.3, -0.9), (x + 1.3, -3.3), (x + 2.6, -3.3)]
        x += 2.6
    teeth += [(20.3, -3.3), (20.3, -1.0)]
    polyline("trace", teeth, 0.45, *z)
    for px in (16.0, 18.3):
        disc("gold", px, 1.85, 0.25, zm, zm + 0.015, 12)
    # Shield print: ESP-32, the Wi-Fi, Bluetooth, FC and CE marks, two lines of text.
    p0, p1 = zs, zs + 0.012
    vtext(M, "silk", "ESP-32", 11.7, 8.3, 1.8, p0, p1, w=0.32, sx=0.8)
    polyline("silk", stadium(8.0, 10.98, 4.35, 1.7), 0.15, p0, p1, closed=True)
    vtext(M, "silk", "Wi", 6.9, 10.98, 1.0, p0, p1, w=0.2)
    prism("silk", stadium(9.05, 10.98, 1.9, 1.3)[:-1], p0, p1)
    vtext(M, "shield", "Fi", 9.05, 10.98, 1.0, p1, p1 + 0.012, w=0.2)
    prism("silk", ngon(11.5, 10.98, 0.85, 24, ry=1.1), p0, p1)
    rune = [(-0.4, -0.45), (0.4, 0.4), (0, 0.85), (0, -0.85), (0.4, -0.4), (-0.4, 0.45)]
    polyline("shield", [(11.5 + u, 10.98 + v) for u, v in rune], 0.14, p1, p1 + 0.012)
    vtext(M, "silk", "FC", 14.2, 10.98, 1.5, p0, p1, w=0.28, sx=0.8)
    vtext(M, "silk", "CE", 17.0, 10.98, 1.6, p0, p1, w=0.28, sx=0.8)
    vtext(M, "silk", "WIFI+BT SoC Inside", 12.1, 13.85, 1.0, p0, p1, w=0.17, sx=0.77)
    vtext(M, "silk", "ISM2.4G 802.11/b/g/n", 12.1, 15.8, 1.0, p0, p1, w=0.17, sx=0.68)
    disc("dimple", 6.56, 19.27, 0.35, p0, p1, 16)


# Official KiCad micro-USB model, placed by the footprint (offset in USB_AT), because a
# connector somebody already modelled is better than a drawn one; here only its pads,
# copied from KiCad's USB_Micro-B_Molex_47346-0001 footprint, whose PCB edge is at +2.67.
USB_AT = (12.425, BY1 - 2.67)
USB_PADS = [(-1.3, -1.46, 0.45, 1.38), (-0.65, -1.46, 0.45, 1.38), (0, -1.46, 0.45, 1.38),
            (0.65, -1.46, 0.45, 1.38), (1.3, -1.46, 0.45, 1.38), (-3.375, 1.2, 1.65, 1.3),
            (-2.4875, -1.375, 1.425, 1.55), (-1.15, 1.2, 1.8, 1.9), (1.55, 1.2, 1.0, 1.9),
            (2.4875, -1.375, 1.425, 1.55), (3.375, 1.2, 1.65, 1.3)]


def usb_pads():
    ux, uy = USB_AT
    for px, py, w, h in USB_PADS:
        box("tin", ux + px - w / 2, uy + py - h / 2, ux + px + w / 2, uy + py + h / 2, ZT, ZT + 0.04)
    text("silk", "+", 9.5, 43.9, 0.9)


def button(x, y, label, lx):
    """3 x 4 mm side-actuated tactile switch, black base, metal cover, black knob."""
    box("plastic", x - 1.75, y - 2.0, x + 1.75, y + 2.0, ZT, ZT + 0.6)
    box("metal", x - 1.7, y - 1.9, x + 1.7, y + 1.9, ZT + 0.6, ZT + 0.75)
    disc("plastic", x, y, 0.8, ZT + 0.75, ZT + 1.35, 20)
    for sx in (-1, 1):
        for sy in (-1, 1):
            box("metal", x + sx * 0.7, y + sy * 2.0, x + sx * 1.5, y + sy * 2.55, ZT, ZT + 0.3)
            box("tin", x + sx * 0.6, y + sy * 1.9, x + sx * 1.6, y + sy * 2.8, ZT, ZT + 0.04)
        strip("silk", (x + sx * 2.15, y - 2.4), (x + sx * 2.15, y + 2.4), 0.15, *SILK)
    text("silk", label, lx, 46.4, 0.9, rot=90, sx=0.8)


def cp2102(x, y):
    """CP2102 in QFN-28 5 x 5 mm."""
    box("chip", x - 2.5, y - 2.5, x + 2.5, y + 2.5, ZT + 0.02, ZT + 0.9)
    for k in range(7):
        o = (k - 3) * 0.5
        for s in (-1, 1):
            box("tin", x + s * 2.4, y + o - 0.12, x + s * 2.6, y + o + 0.12, ZT, ZT + 0.2)
            box("tin", x + o - 0.12, y + s * 2.4, x + o + 0.12, y + s * 2.6, ZT, ZT + 0.2)
    for s, dy in (("SILABS", -1.2), ("CP2102", -0.4), ("FFC03X", 0.4), ("2433+", 1.2)):
        text("laser", s, x, y + dy, 0.5, z=ZT + 0.9, w=0.08)
    disc("dimple", x - 1.9, y - 1.9, 0.2, ZT + 0.9, ZT + 0.905, 12)


def ams1117(x, y):
    """AMS1117-3.3 in SOT-223: three leads toward the USB end, the tab toward the module."""
    prism("chip", [(x - 3.25, y - 1.75), (x + 3.25, y - 1.75), (x + 3.25, y + 1.75), (x - 3.25, y + 1.75)],
          ZT + 0.1, ZT + 1.7,
          poly_top=[(x - 3.1, y - 1.6), (x + 3.1, y - 1.6), (x + 3.1, y + 1.6), (x - 3.1, y + 1.6)])
    for dx in (-2.3, 0, 2.3):
        box("tin", x + dx - 0.35, y + 1.75, x + dx + 0.35, y + 2.6, ZT + 0.45, ZT + 0.7)
        box("tin", x + dx - 0.35, y + 2.45, x + dx + 0.35, y + 3.4, ZT, ZT + 0.25)
        box("tin", x + dx - 0.55, y + 2.3, x + dx + 0.55, y + 4.1, ZT, ZT + 0.04)
    box("tin", x - 1.5, y - 1.75, x + 1.5, y - 2.6, ZT + 0.45, ZT + 0.7)
    box("tin", x - 1.5, y - 2.45, x + 1.5, y - 3.4, ZT, ZT + 0.25)
    box("tin", x - 1.8, y - 2.4, x + 1.8, y - 4.3, ZT, ZT + 0.04)
    text("laser", "AMS1117", x, y - 0.4, 0.65, z=ZT + 1.7, w=0.1)
    text("laser", "3.3", x, y + 0.6, 0.65, z=ZT + 1.7, w=0.1)


def sot23(x, y, label, lx, ly):
    box("chip", x - 1.45, y - 0.65, x + 1.45, y + 0.65, ZT + 0.1, ZT + 1.0)
    for dx, s in ((0, -1), (-0.95, 1), (0.95, 1)):
        box("tin", x + dx - 0.2, y + s * 0.65, x + dx + 0.2, y + s * 1.2, ZT, ZT + 0.3)
        box("tin", x + dx - 0.3, y + s * 0.9, x + dx + 0.3, y + s * 1.45, ZT, ZT + 0.04)
    text("silk", label, lx, ly, 0.9)


def build():
    board()
    header_pins()
    wroom()
    usb_pads()
    button(5.1, 46.8, "RST", 7.8)
    button(19.75, 46.8, "BOOT", 16.95)
    cp2102(13.9, 37.0)
    ams1117(6.44, 37.55)

    # K24 diode (SOD-123) between the USB socket and the CP2102.
    box("chip", 12.05, 40.65, 14.75, 42.25, ZT, ZT + 1.0)
    for s in (-1, 1):
        box("tin", 13.4 + s * 1.35, 41.15, 13.4 + s * 1.85, 41.75, ZT, ZT + 0.15)
    text("laser", "K24", 13.4, 41.45, 0.55, z=ZT + 1.0, w=0.09)
    silk_rect(11.3, 40.4, 15.5, 42.5)

    # 10 uF 16 V polymer capacitor (purple) and the "C106" part with its blue mark.
    prism("polymer", [(7.35, 29.95), (10.85, 29.95), (10.85, 32.75), (7.35, 32.75)], ZT + 0.1, ZT + 1.9,
          poly_top=[(7.5, 30.1), (10.7, 30.1), (10.7, 32.6), (7.5, 32.6)])
    for s in (-1, 1):
        box("tin", 9.1 + s * 1.75, 30.25, 9.1 + s * 2.05, 32.45, ZT, ZT + 1.0)
    text("polymer_mark", "106", 9.1, 30.9, 0.6, z=ZT + 1.9, w=0.1)
    text("polymer_mark", "16V", 9.1, 31.8, 0.6, z=ZT + 1.9, w=0.1)
    box("chip", 8.2, 26.9, 11.4, 28.5, ZT, ZT + 1.0)
    for s in (-1, 1):
        box("tin", 9.8 + s * 1.6, 27.3, 9.8 + s * 1.95, 28.1, ZT, ZT + 0.15)
    box("blue", 8.25, 26.95, 9.15, 28.45, ZT + 1.0, ZT + 1.01)
    text("silk", "C106", 10.25, 27.7, 0.6, z=ZT + 1.0, w=0.1)
    silk_rect(6.7, 26.2, 12.9, 29.2)

    # Ceramics with round silk rings, LED and resistors with silk frames.
    for cy in (27.5, 31.4):
        two_pin(5.2, cy, 1.6, 0.8, 0.8, False, "ceramic", 0.3)
        polyline("silk", stadium(5.2, cy, 2.8, 1.5, along_x=False), 0.15, *SILK)
    for cy in (36.85, 38.85, 40.95, 43.0):
        two_pin(19.4, cy, 1.6, 0.8, 0.8, True, "ceramic", 0.3)
        polyline("silk", stadium(19.4, cy, 2.9, 1.45), 0.15, *SILK)
    two_pin(19.4, 34.6, 1.6, 0.8, 0.6, True, "led_body", 0.3)
    silk_rect(17.9, 33.8, 20.9, 35.4)
    for (rx, ry), mark in (((19.4, 32.6), "102"), ((19.4, 30.6), "E01"), ((15.0, 30.6), "E01")):
        z = two_pin(rx, ry, 1.6, 0.8, 0.45, True, "resistor", 0.3)
        text("silk", mark, rx, ry, 0.4, z=z, w=0.07)
        silk_rect(rx - 1.4, ry - 0.75, rx + 1.4, ry + 0.75)
    sot23(15.0, 28.4, "Q2", 16.6, 27.0)
    sot23(19.4, 28.4, "Q1", 21.0, 27.0)
    for rx, mark in zip((6.56, 8.15, 9.89, 11.63, 13.69, 15.28, 17.18, 19.24),
                        ("103", "103", "103", "472", None, "332", "103", "102")):
        if mark is None:
            two_pin(rx, 24.8, 1.6, 0.8, 0.8, False, "ceramic", 0.3)
            polyline("silk", stadium(rx, 24.8, 2.6, 1.3, along_x=False), 0.13, *SILK)
        else:
            z = two_pin(rx, 24.8, 1.6, 0.8, 0.45, False, "resistor", 0.3)
            text("silk", mark, rx, 24.8, 0.35, z=z, w=0.06, rot=90)
            silk_rect(rx - 0.65, 23.55, rx + 0.65, 26.05, w=0.12)


build()
M.write(OUT, "38-pin ESP32 dev board, generated by hardware/tools/gen_esp32_model.py")
