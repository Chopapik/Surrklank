#!/usr/bin/env python3
"""Write the simple VRML carrier box of the ESP32 dev board (no official model exists).

Writes hardware/lib/3d/esp32-devkitc-38-carrier.wrl: boxes in the real outer
dimensions (about +-1 mm), meant for renders only: render_boards.py attaches it
to a temporary copy of each board file, so the board files and the footprint
stay untouched. The detailed DRV8833 breakout comes from gen_drv8833_model.py.

Axes: model X is footprint X, model Y is footprint -Y (KiCad flips Y for 3D),
Z is up from the board surface. Values are millimetres; the footprint's
`(scale 0.3937)` converts them, because KiCad reads VRML in 0.1-inch units.
"""
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "lib" / "3d"


def box(x0, y0, x1, y1, z0, z1, rgb):
    """Box from footprint-space corners (x0,y0)-(x1,y1), heights z0..z1."""
    cx, cy, cz = (x0 + x1) / 2, -(y0 + y1) / 2, (z0 + z1) / 2
    sx, sy, sz = abs(x1 - x0), abs(y1 - y0), z1 - z0
    r, g, b = rgb
    return (f"Transform {{ translation {cx:.3f} {cy:.3f} {cz:.3f} children Shape {{\n"
            f"  appearance Appearance {{ material Material {{ diffuseColor {r} {g} {b} "
            f"specularColor 0.4 0.4 0.4 shininess 0.3 }} }}\n"
            f"  geometry Box {{ size {sx:.3f} {sy:.3f} {sz:.3f} }} }} }}\n")


def write(name, boxes):
    text = "#VRML V2.0 utf8\n" + "".join(box(*b) for b in boxes)
    (OUT / name).write_text(text)


BLACK, BLACKPCB, DARK = (0.08, 0.08, 0.09), (0.06, 0.07, 0.08), (0.12, 0.12, 0.14)

# Bare carrier of the ESP32 38-pin dev board (about 28 x 55.3 mm, y -4.8..50.52,
# 1.6 mm thick, resting on the 8.5 mm female headers). Everything else on the
# board (sockets, WROOM-32 module, micro-USB) is an official KiCad model, see
# render_boards.py. Here: only the PCB, the CP2102 and the two buttons.
esp = [
    (-1.3, -4.8, 26.7, 50.52, 8.5, 10.1, BLACKPCB),     # carrier PCB
    (3.0, 37.0, 8.0, 42.0, 10.1, 11.0, BLACK),          # CP2102
    (1.5, 31.0, 4.5, 34.0, 10.1, 12.0, DARK),           # button
    (20.4, 31.0, 23.4, 34.0, 10.1, 12.0, DARK),
]

OUT.mkdir(parents=True, exist_ok=True)
write("esp32-devkitc-38-carrier.wrl", esp)
print("wrote", OUT)
