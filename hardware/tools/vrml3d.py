"""Small VRML mesh writer and stroke font for the plug-in module 3D models.

Used by gen_drv8833_model.py and gen_esp32_model.py. Shapes are given in
footprint coordinates (x right, y down, millimetres) and stored in model
coordinates (y flipped, z up), because KiCad flips Y between footprint and 3D
model. One Shape per material keeps the files small and fast to load.
"""
import math


class Mesh:
    def __init__(self, materials):
        # name: (diffuse rgb, specular rgb, shininess, transparency)
        self.materials = materials
        self.parts = {name: ([], []) for name in materials}   # name -> (points, faces)

    # ------------------------------------------------------------ low level
    def add(self, mat, points, faces):
        pts, fs = self.parts[mat]
        base = len(pts)
        pts.extend(points)
        fs.extend([i + base for i in f] for f in faces)

    @staticmethod
    def ccw(poly):
        """Polygon in footprint coords -> model coords (y flipped), counter-clockwise."""
        pts = [(x, -y) for x, y in poly]
        area = sum(pts[i][0] * pts[i - 1][1] - pts[i - 1][0] * pts[i][1] for i in range(len(pts)))
        return pts if area < 0 else pts[::-1]

    # ------------------------------------------------------------ solids
    def prism(self, mat, poly, z0, z1, poly_top=None):
        """Convex polygon extruded from z0 to z1 (poly_top: other outline on top, same count)."""
        lo = self.ccw(poly)
        hi = self.ccw(poly_top) if poly_top else lo
        n = len(lo)
        points = [(x, y, z0) for x, y in lo] + [(x, y, z1) for x, y in hi]
        faces = [[i, (i + 1) % n, n + (i + 1) % n, n + i] for i in range(n)]
        faces += [list(range(n, 2 * n)), list(range(n - 1, -1, -1))]
        self.add(mat, points, faces)

    def box(self, mat, x0, y0, x1, y1, z0, z1):
        self.prism(mat, [(x0, y0), (x1, y0), (x1, y1), (x0, y1)], z0, z1)

    def disc(self, mat, cx, cy, r, z0, z1, n=20):
        self.prism(mat, ngon(cx, cy, r, n), z0, z1)

    def strip(self, mat, a, b, w, z0, z1):
        """Straight line from a to b, w wide, with square caps."""
        (x0, y0), (x1, y1) = a, b
        length = math.hypot(x1 - x0, y1 - y0) or 1e-6
        ux, uy = (x1 - x0) / length, (y1 - y0) / length
        nx, ny, e = -uy * w / 2, ux * w / 2, w / 2
        x0, y0, x1, y1 = x0 - ux * e, y0 - uy * e, x1 + ux * e, y1 + uy * e
        self.prism(mat, [(x0 + nx, y0 + ny), (x1 + nx, y1 + ny), (x1 - nx, y1 - ny), (x0 - nx, y0 - ny)], z0, z1)

    def polyline(self, mat, pts, w, z0, z1, closed=False):
        seq = pts + [pts[0]] if closed else pts
        for a, b in zip(seq, seq[1:]):
            self.strip(mat, a, b, w, z0, z1)

    def holed_square(self, mat, cx, cy, half, r, z0, z1, n=32, wall=None):
        """Square plate 2*half wide with a round hole r: a board corner around a mounting hole.

        wall: material of the hole wall (default mat)."""
        outer, inner = [], []
        for k in range(n):
            t = 2 * math.pi * k / n
            c, s = math.cos(t), math.sin(t)
            m = max(abs(c), abs(s))
            outer.append((cx + half * c / m, -cy + half * s / m))   # model coords, CCW
            inner.append((cx + r * c, -cy + r * s))
        pts = ([(x, y, z1) for x, y in outer] + [(x, y, z1) for x, y in inner] +
               [(x, y, z0) for x, y in outer] + [(x, y, z0) for x, y in inner])
        top = [[k, (k + 1) % n, n + (k + 1) % n, n + k] for k in range(n)]
        bot = [[2 * n + k, 3 * n + k, 3 * n + (k + 1) % n, 2 * n + (k + 1) % n] for k in range(n)]
        self.add(mat, pts, top + bot)
        hole = [(x, y, z0) for x, y in inner] + [(x, y, z1) for x, y in inner]
        self.add(wall or mat, hole, [[k, n + k, n + (k + 1) % n, (k + 1) % n] for k in range(n)])

    # ------------------------------------------------------------ output
    def write(self, path, header):
        out = [f"#VRML V2.0 utf8\n# {header}\n"]
        for name, (pts, faces) in self.parts.items():
            if not faces:
                continue
            (r, g, b), (sr, sg, sb), shin, tr = self.materials[name]
            coords = ",\n".join(f"{x:.4f} {y:.4f} {z:.4f}" for x, y, z in pts)
            index = ",\n".join(",".join(map(str, f)) + ",-1" for f in faces)
            out.append(
                f"Shape {{ # {name}\n"
                f"  appearance Appearance {{ material Material {{ diffuseColor {r} {g} {b} "
                f"specularColor {sr} {sg} {sb} shininess {shin} transparency {tr} }} }}\n"
                f"  geometry IndexedFaceSet {{ creaseAngle 0.5 solid TRUE\n"
                f"    coord Coordinate {{ point [\n{coords}\n] }}\n"
                f"    coordIndex [\n{index}\n] }}\n}}\n")
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("".join(out))
        print("wrote", path, sum(len(f) for _, f in self.parts.values()), "faces")


# ---------------------------------------------------------------- outlines
def ngon(cx, cy, r, n=20, phase=0.0, ry=None):
    ry = r if ry is None else ry
    return [(cx + r * math.cos(phase + 2 * math.pi * k / n),
             cy + ry * math.sin(phase + 2 * math.pi * k / n)) for k in range(n)]


def octagon(cx, cy, w, c):
    """Octagon w wide (flat to flat) with corners cut by c."""
    h = w / 2
    return [(cx - h + c, cy - h), (cx + h - c, cy - h), (cx + h, cy - h + c), (cx + h, cy + h - c),
            (cx + h - c, cy + h), (cx - h + c, cy + h), (cx - h, cy + h - c), (cx - h, cy - h + c)]


def stadium(cx, cy, length, width, along_x=True, n=8):
    """Rounded-end outline (a silk ring around a small capacitor), closed point list."""
    r, half = width / 2, length / 2 - width / 2
    pts = []
    for end, a0 in ((1, -math.pi / 2), (-1, math.pi / 2)):
        for k in range(n + 1):
            a = a0 + math.pi * k / n
            u, v = end * half + r * math.cos(a), r * math.sin(a)
            pts.append((cx + u, cy + v) if along_x else (cx + v, cy + u))
    return pts


# ---------------------------------------------------------------- stroke font
# Glyphs on a 4 x 6 grid, y up, baseline 0; lowercase x-height 4.
_O = [(1, 0), (3, 0), (4, 1), (4, 5), (3, 6), (1, 6), (0, 5), (0, 1), (1, 0)]
_P = [(0, 0), (0, 6), (3, 6), (4, 5), (4, 4), (3, 3), (0, 3)]
GLYPHS = {
    "0": [_O],
    "1": [[(1, 5), (2, 6), (2, 0)], [(1, 0), (3, 0)]],
    "2": [[(0, 5), (1, 6), (3, 6), (4, 5), (4, 4), (0, 0), (4, 0)]],
    "3": [[(0, 5), (1, 6), (3, 6), (4, 5), (4, 4), (3, 3), (1.5, 3)],
          [(3, 3), (4, 2), (4, 1), (3, 0), (1, 0), (0, 1)]],
    "4": [[(3, 0), (3, 6), (0, 2), (4, 2)]],
    "5": [[(4, 6), (0, 6), (0, 3.5), (3, 3.5), (4, 2.5), (4, 1), (3, 0), (1, 0), (0, 1)]],
    "6": [[(3.5, 6), (1, 6), (0, 5), (0, 1), (1, 0), (3, 0), (4, 1), (4, 2), (3, 3), (0, 3)]],
    "7": [[(0, 6), (4, 6), (1.5, 0)]],
    "8": [[(1, 3), (0, 4), (0, 5), (1, 6), (3, 6), (4, 5), (4, 4), (3, 3), (1, 3),
           (0, 2), (0, 1), (1, 0), (3, 0), (4, 1), (4, 2), (3, 3)]],
    "9": [[(4, 3), (1, 3), (0, 4), (0, 5), (1, 6), (3, 6), (4, 5), (4, 1), (3, 0), (0.5, 0)]],
    "A": [[(0, 0), (0, 4), (2, 6), (4, 4), (4, 0)], [(0, 3), (4, 3)]],
    "B": [[(0, 0), (0, 6), (3, 6), (4, 5), (4, 4), (3, 3), (0, 3)],
          [(3, 3), (4, 2), (4, 1), (3, 0), (0, 0)]],
    "C": [[(4, 5), (3, 6), (1, 6), (0, 5), (0, 1), (1, 0), (3, 0), (4, 1)]],
    "D": [[(0, 0), (0, 6), (2.5, 6), (4, 4.5), (4, 1.5), (2.5, 0), (0, 0)]],
    "E": [[(4, 6), (0, 6), (0, 0), (4, 0)], [(0, 3), (3, 3)]],
    "F": [[(4, 6), (0, 6), (0, 0)], [(0, 3), (3, 3)]],
    "G": [[(4, 5), (3, 6), (1, 6), (0, 5), (0, 1), (1, 0), (3, 0), (4, 1), (4, 3), (2, 3)]],
    "H": [[(0, 0), (0, 6)], [(4, 0), (4, 6)], [(0, 3), (4, 3)]],
    "I": [[(1, 0), (3, 0)], [(2, 0), (2, 6)], [(1, 6), (3, 6)]],
    "J": [[(1, 6), (4, 6)], [(3, 6), (3, 1), (2, 0), (1, 0), (0, 1)]],
    "K": [[(0, 0), (0, 6)], [(4, 6), (0, 2)], [(1.3, 3.3), (4, 0)]],
    "L": [[(0, 6), (0, 0), (4, 0)]],
    "M": [[(0, 0), (0, 6), (2, 3), (4, 6), (4, 0)]],
    "N": [[(0, 0), (0, 6), (4, 0), (4, 6)]],
    "O": [_O],
    "P": [_P],
    "Q": [_O, [(2.5, 1.5), (4, 0)]],
    "R": [_P, [(2, 3), (4, 0)]],
    "S": [[(4, 5), (3, 6), (1, 6), (0, 5), (0, 4), (1, 3), (3, 3), (4, 2), (4, 1), (3, 0), (1, 0), (0, 1)]],
    "T": [[(0, 6), (4, 6)], [(2, 6), (2, 0)]],
    "U": [[(0, 6), (0, 1), (1, 0), (3, 0), (4, 1), (4, 6)]],
    "V": [[(0, 6), (2, 0), (4, 6)]],
    "W": [[(0, 6), (1, 0), (2, 4), (3, 0), (4, 6)]],
    "X": [[(0, 0), (4, 6)], [(0, 6), (4, 0)]],
    "+": [[(0, 3), (4, 3)], [(2, 1), (2, 5)]],
    "-": [[(0.8, 3), (3.2, 3)]],
    ".": [[(1.8, 0), (2.2, 0)]],
    "/": [[(0.5, 0), (3.5, 6)]],
    "b": [[(0, 6), (0, 0)], [(0, 1), (1, 0), (3, 0), (4, 1), (4, 3), (3, 4), (1, 4), (0, 3)]],
    "c": [[(4, 3.3), (3, 4), (1, 4), (0, 3), (0, 1), (1, 0), (3, 0), (4, 0.7)]],
    "d": [[(4, 6), (4, 0)], [(4, 1), (3, 0), (1, 0), (0, 1), (0, 3), (1, 4), (3, 4), (4, 3)]],
    "e": [[(0, 2), (4, 2), (4, 3), (3, 4), (1, 4), (0, 3), (0, 1), (1, 0), (3.5, 0)]],
    "g": [[(4, 4), (4, -1), (3, -2), (1, -2)], [(4, 3), (3, 4), (1, 4), (0, 3), (0, 1), (1, 0), (3, 0), (4, 1)]],
    "i": [[(2, 0), (2, 4)], [(2, 5.3), (2, 5.8)]],
    "l": [[(2, 6), (2, 0)]],
    "n": [[(0, 0), (0, 4)], [(0, 3), (1, 4), (3, 4), (4, 3), (4, 0)]],
    "o": [[(1, 0), (3, 0), (4, 1), (4, 3), (3, 4), (1, 4), (0, 3), (0, 1), (1, 0)]],
    "p": [[(0, -2), (0, 4)], [(0, 3), (1, 4), (3, 4), (4, 3), (4, 1), (3, 0), (1, 0), (0, 1)]],
    "s": [[(4, 3.5), (3, 4), (1, 4), (0, 3.2), (1, 2), (3, 2), (4, 0.8), (3, 0), (1, 0), (0, 0.5)]],
    " ": [],
}
ADVANCE = 5.6


def text(mesh, mat, s, x, y, h, z0, z1, *, w=None, rot=0, align="center", sx=1.0, mirror_x=None):
    """Stroke text, cap height h, centred vertically on (x, y), from z0 to z1.

    rot is counter-clockwise in degrees as seen by the reader; sx narrows the
    letters. mirror_x: text on the bottom side, laid out as seen from below
    and mirrored onto the footprint around x = mirror_x / 2 (x -> mirror_x - x).
    """
    k = h / 6
    w = w or h * 0.15
    width = (len(s) * ADVANCE - (ADVANCE - 4)) * k * sx
    dx = {"left": 0, "center": -width / 2, "right": -width}[align]
    c, sn = math.cos(math.radians(rot)), math.sin(math.radians(rot))

    def place(u, v):
        lx, ly = dx + u * k * sx, v * k - h / 2
        px, py = x + lx * c - ly * sn, y - (lx * sn + ly * c)
        return (mirror_x - px, py) if mirror_x is not None else (px, py)

    for i, ch in enumerate(s):
        for line in GLYPHS[ch]:
            mesh.polyline(mat, [place(i * ADVANCE + u, v) for u, v in line], w, z0, z1)
