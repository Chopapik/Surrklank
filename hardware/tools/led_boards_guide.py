#!/usr/bin/env python3
"""Write the hand-soldering guide for the two actuator LED perfboards.

The boards are 50 x 70 mm double-sided perfboards with 24 columns and 18 rows
of isolated pads. The print names a hole by its column letter A-X (along the
long edge, A on the left) and row number 1-18 (along the short edge, 1 at the
bottom), e.g. I10. The lists below use a grid key instead, column number plus
row letter ('9J' = column 9, row index 9), and show() turns it into the printed
name. Every component pin and every wire is listed here once; the script checks
that no hole carries two nets and that bare wires only join neighbouring holes,
then draws a top view (parts) and a mirrored bottom view (wires).

Usage: python3 hardware/tools/led_boards_guide.py [output.html]
"""
from __future__ import annotations

import html
import sys
from pathlib import Path

COLS, ROWS = 24, 18
ROW_NAMES = "ABCDEFGHIJKLMNOPQR"  # grid-key rows: A at the bottom edge, R at the top edge
COL_PRINT = "ABCDEFGHIJKLMNOPQRSTUVWX"  # printed column letters, left to right


def hole(name: str) -> tuple[int, int]:
    """'2Q' -> (column 2, row index of Q)."""
    col, row = int(name[:-1]), name[-1]
    assert 1 <= col <= COLS and row in ROW_NAMES, name
    return col, ROW_NAMES.index(row)


def show(name: str) -> str:
    """Grid key '9J' -> printed hole name 'I10'."""
    col, row = hole(name)
    return f"{COL_PRINT[col - 1]}{row + 1}"


def neighbours(a: str, b: str) -> bool:
    (c1, r1), (c2, r2) = hole(a), hole(b)
    return abs(c1 - c2) + abs(r1 - r2) == 1


NET_STYLE = {
    "GND": ("#111111", "masa GND"),
    "+5V": ("#d81b1b", "+5 V"),
    "3V3": ("#ff8a00", "3,3 V"),
    "DATA": ("#1e88ff", "DATA"),
    "CLK": ("#8e44ad", "CLK"),
    "LATCH": ("#00897b", "LATCH"),
    "OE": ("#8d6e63", "/OE"),
}


def net_colour(net: str) -> str:
    for prefix, (colour, _) in NET_STYLE.items():
        if net == prefix or net.startswith(prefix + "_"):
            return colour
    return "#2e7d32"  # LED drive and anode nets


class Board:
    def __init__(self, key: str, title: str, place: str):
        self.key, self.title, self.place = key, title, place
        self.pins: dict[str, str] = {}  # hole -> net
        self.owner: dict[str, str] = {}  # hole -> part reference
        self.parts: list[dict] = []
        self.bare: list[tuple[str, list[str]]] = []
        self.insulated: list[tuple[str, str, str]] = []

    def part(self, ref: str, kind: str, value: str, pins: dict[str, str], **draw) -> None:
        for h, net in pins.items():
            assert h not in self.pins, f"{self.key}: {h} used by {self.owner[h]} and {ref}"
            hole(h)
            self.pins[h], self.owner[h] = net, ref
        self.parts.append({"ref": ref, "kind": kind, "value": value, "pins": pins, **draw})

    def wire(self, net: str, *path: str) -> None:
        self.bare.append((net, list(path)))

    def jumper(self, net: str, a: str, b: str) -> None:
        self.insulated.append((net, a, b))

    def check(self) -> None:
        used = dict(self.pins)
        for net, path in self.bare:
            for a, b in zip(path, path[1:]):
                assert neighbours(a, b), f"{self.key}: bare {net} jumps {a}-{b}"
            for h in path:
                hole(h)
                if h in used:
                    assert used[h] == net, f"{self.key}: bare {net} touches {h} ({used[h]})"
                used[h] = net
        for net, a, b in self.insulated:
            for h in (a, b):
                assert used.get(h) == net, f"{self.key}: jumper {net} ends on {h} ({used.get(h)})"
        # Every net with more than one pin must be connected.
        graph: dict[str, set[str]] = {}

        def join(a: str, b: str) -> None:
            graph.setdefault(a, set()).add(b)
            graph.setdefault(b, set()).add(a)

        for _, path in self.bare:
            for a, b in zip(path, path[1:]):
                join(a, b)
        for _, a, b in self.insulated:
            join(a, b)
        nets: dict[str, list[str]] = {}
        for h, net in self.pins.items():
            if not net.startswith("NC"):
                nets.setdefault(net, []).append(h)
        for net, holes in nets.items():
            seen, todo = set(), [holes[0]]
            while todo:
                h = todo.pop()
                if h in seen:
                    continue
                seen.add(h)
                todo.extend(graph.get(h, ()))
            missing = [h for h in holes if h not in seen]
            assert not missing, f"{self.key}: net {net} does not reach {missing}"


def dip16(board: Board, ref: str, col: int, bottom: str, top: str, nets: dict[int, str]) -> None:
    """DIP-16 with the notch left: pins 1-8 in row `bottom` from `col`, 16-9 in row `top`."""
    pins = {}
    for i in range(8):
        pins[f"{col + i}{bottom}"] = nets[i + 1]
        pins[f"{col + i}{top}"] = nets[16 - i]
    board.part(ref, "dip16", "74HC595", pins, col=col, bottom=bottom, top=top)


def idc(board: Board, ref: str, value: str, col: int, n: int, odd: dict[int, str]) -> None:
    """Box header in columns col.., key notch toward the board edge (row 18).
    Odd pins in row Q and even pins (GND) in row P, both numbered from the right
    end, because seen from the parts side a keyed plug has pin 2 beside pin 1
    and pin 3 next to pin 1 in its row (KiCad Connector_IDC footprint, key on
    the odd-row wall); numbering from the left is the mirror image, which no
    keyed plug fits."""
    pins, num, last = {}, {}, col + n // 2 - 1
    for i in range(n // 2):
        q, e = f"{last - i}Q", f"{last - i}P"
        pins[q], num[q] = odd.get(2 * i + 1, f"NC_{ref}_{2 * i + 1}"), 2 * i + 1
        pins[e], num[e] = "GND", 2 * i + 2
    board.part(ref, "idc", value, pins, col=col, n=n, num=num, pin1=f"{last}Q")


SR_NETS = {  # 74HC595 pins shared by both boards
    8: "GND", 16: "3V3", 10: "3V3",
}


def board_hdd() -> Board:
    b = Board("hdd", "Płytka 1: HDD", "pod obudową magnetowidu; przyjmuje taśmę z modułu i zasilanie")
    idc(b, "J1", "IDC-16 z obudową, z OUT (J2) modułu aktuatorów", 2, 16,
        {1: "DATA", 3: "CLK", 5: "LATCH", 7: "OE"})
    idc(b, "J3", "IDC-10 z obudową, do płytki 2", 17, 10,
        {1: "3V3", 3: "OE_OUT", 5: "LATCH_OUT", 7: "CLK_OUT", 9: "DATA_OUT"})
    b.part("J2", "kf301", "KF301 2-pin, +5 V i GND z zasilacza", {"2M": "+5V", "2K": "GND"})
    b.part("U2", "to92", "MCP1700-3302E (TO-92)", {"4L": "GND", "5L": "+5V", "6L": "3V3"})
    b.part("C1", "cap", "1 µF ceramiczny (wejście stabilizatora)", {"4N": "+5V", "5N": "GND"})
    b.part("C2", "cap", "1 µF ceramiczny (wyjście stabilizatora)", {"4J": "GND", "5J": "3V3"})
    b.part("C3", "cap", "100 nF ceramiczny przy U1", {"9N": "3V3", "10N": "GND"})
    leds = [2 + 3 * i for i in range(8)]
    sr = dict(SR_NETS)
    sr.update({15: "LED1", 1: "LED2", 2: "LED3", 3: "LED4", 4: "LED5", 5: "LED6", 6: "LED7", 7: "LED8",
               14: "DATA", 13: "OE", 12: "LATCH", 11: "CLK", 9: "DATA_U1"})
    dip16(b, "U1", 9, "J", "M", sr)
    for i, (col, net) in enumerate(zip((18, 19, 20, 21), ("DATA_U1", "CLK", "LATCH", "OE"))):
        out = ("DATA_OUT", "CLK_OUT", "LATCH_OUT", "OE_OUT")[i]
        b.part(f"R{9 + i}", "res", "100 Ω, pionowo", {f"{col}M": net, f"{col}L": out})
    for i, col in enumerate(leds):
        b.part(f"R{i + 1}", "res", "470 Ω, pionowo", {f"{col}H": f"LED{i + 1}", f"{col}G": f"A{i + 1}"})
        b.part(f"D{i + 1}", "led_v", f"czerwona 5 mm, HDD {i + 1}" + (" (na przyszłość)" if i >= 4 else ""),
               {f"{col}E": f"A{i + 1}", f"{col}D": "GND"}, label=f"HDD{i + 1}")
    # Bare wires on the bottom: buses first, then short bridges.
    b.wire("GND", *[f"1{r}" for r in "DEFGHIJKLMNOP"])
    b.wire("GND", *[f"{c}P" for c in range(1, 22)])
    b.wire("GND", *[f"{c}D" for c in range(1, 24)])
    b.wire("GND", "1K", "2K")
    b.wire("GND", "4L", "4K", "3K", "2K")
    b.wire("GND", "4J", "4K")
    b.wire("GND", "5N", "5O", "5P")
    b.wire("GND", "10N", "10O", "10P")
    b.wire("GND", "16J", "16I", "16H", "16G", "16F", "16E", "16D")
    b.wire("+5V", "2M", "3M", "4M", "5M", "5L")
    b.wire("+5V", "4M", "4N")
    b.wire("3V3", "6L", "6K", "6J", "5J")
    b.wire("3V3", *[f"{c}L" for c in range(6, 17)])
    b.wire("3V3", "9L", "9M", "9N")
    b.wire("3V3", "15L", "15M")
    b.wire("DATA_U1", "16M", "17M", "18M")
    for i, col in enumerate(leds):
        b.wire(f"A{i + 1}", f"{col}G", f"{col}F", f"{col}E")
    # Insulated wires.
    b.jumper("3V3", "16L", "21Q")
    b.jumper("DATA", "9Q", "11M")
    b.jumper("CLK", "8Q", "14M")
    b.jumper("CLK", "14M", "19M")
    b.jumper("LATCH", "7Q", "13M")
    b.jumper("LATCH", "13M", "20M")
    b.jumper("OE", "6Q", "12M")
    b.jumper("OE", "12M", "21M")
    b.jumper("DATA_OUT", "18L", "17Q")
    b.jumper("CLK_OUT", "19L", "18Q")
    b.jumper("LATCH_OUT", "20L", "19Q")
    b.jumper("OE_OUT", "21L", "20Q")
    for i, (src, col) in enumerate(zip(("10M", "9J", "10J", "11J", "12J", "13J", "14J", "15J"), leds)):
        b.jumper(f"LED{i + 1}", src, f"{col}H")
    return b


def board_lsm() -> Board:
    b = Board("lsm", "Płytka 2: LSM", "środek obudowy magnetowidu; tylko taśma IDC-10 z płytki 1")
    idc(b, "J1", "IDC-10 z obudową, z płytki 1", 11, 10,
        {1: "3V3", 3: "OE", 5: "LATCH", 7: "CLK", 9: "DATA"})
    b.part("C1", "cap", "100 nF ceramiczny przy U1", {"9M": "3V3", "10M": "GND"})
    sr = dict(SR_NETS)
    sr.update({15: "LED1", 1: "LED2", 2: "LED3", 3: "LED4", 4: "NC_QE", 5: "NC_QF", 6: "NC_QG", 7: "NC_QH",
               14: "DATA", 13: "OE", 12: "LATCH", 11: "CLK", 9: "NC_QH2"})
    dip16(b, "U1", 9, "H", "K", sr)
    # No series resistors: each green LED is bridged straight to its 595 output.
    for i, col in enumerate((9, 10, 11, 12)):
        b.wire(f"LED{i + 1}", f"{col}F", f"{col}E")
    for i, (a, k) in enumerate((("2Q", "3Q"), ("22Q", "23Q"), ("2B", "3B"), ("22B", "23B"))):
        b.part(f"D{i + 1}", "led_h", f"zielona 5 mm, LSM {i + 1}", {a: f"LED{i + 1}", k: "GND"}, label=f"LSM{i + 1}")
    b.wire("GND", *[f"{c}P" for c in range(3, 24)])
    b.wire("GND", "3P", "3Q")
    b.wire("GND", *[f"23{r}" for r in "QPONMLKJIHGFEDC"])
    b.wire("GND", *[f"{c}C" for c in range(3, 24)])
    b.wire("GND", "3C", "3B")
    b.wire("GND", "23C", "23B")
    b.wire("GND", "10M", "10N", "10O", "10P")
    b.wire("GND", "16H", "16G", "16F", "16E", "16D", "16C")
    b.wire("3V3", "9N", "9M", "9L", "9K")
    b.wire("3V3", *[f"{c}L" for c in range(9, 16)])
    b.wire("3V3", "15L", "15K")
    b.jumper("3V3", "15Q", "9N")
    b.jumper("DATA", "11Q", "11K")
    b.jumper("CLK", "12Q", "14K")
    b.jumper("LATCH", "13Q", "13K")
    b.jumper("OE", "14Q", "12K")
    for i, (src, dst) in enumerate((("10K", "9F"), ("9H", "10F"), ("10H", "11F"), ("11H", "12F"))):
        b.jumper(f"LED{i + 1}", src, dst)
    for i, (src, dst) in enumerate((("9E", "2Q"), ("10E", "22Q"), ("11E", "2B"), ("12E", "22B"))):
        b.jumper(f"LED{i + 1}", src, dst)
    return b


# ---------------------------------------------------------------- drawing
P = 26.0  # hole pitch in px
MM = P / 2.54
BW, BH = 70 * MM, 50 * MM
PAD = 34  # room for edge labels


def svg_board(b: Board, bottom: bool) -> str:
    W, H = BW + 2 * PAD, BH + 2 * PAD
    ox = PAD + (BW - (COLS - 1) * P) / 2
    oy = PAD + (BH - (ROWS - 1) * P) / 2

    def xy(h: str) -> tuple[float, float]:
        c, r = hole(h)
        # The bottom view is the board flipped over its long edge: columns keep
        # A-X left to right, rows run 1 at the top to 18 at the bottom.
        return ox + (c - 1) * P, oy + (r if bottom else ROWS - 1 - r) * P

    o = [f'<svg viewBox="0 0 {W:.0f} {H:.0f}" role="img" aria-label="{html.escape(b.title)}, '
         f'{"widok od spodu (lustrzany)" if bottom else "widok od strony elementów"}">']
    o.append(f'<rect x="{PAD}" y="{PAD}" width="{BW:.1f}" height="{BH:.1f}" rx="5" class="pcb"/>')
    for dx in (PAD + 7, PAD + BW - 7):
        for dy in (PAD + 7, PAD + BH - 7):
            o.append(f'<circle cx="{dx:.1f}" cy="{dy:.1f}" r="5" class="mount"/>')
    for c in range(1, COLS + 1):
        x, _ = xy(f"{c}A")
        for ty in (PAD + BH + 22, PAD - 10):
            o.append(f'<text x="{x:.1f}" y="{ty:.1f}" class="axis">{COL_PRINT[c - 1]}</text>')
    for r in ROW_NAMES:
        _, y = xy(f"1{r}")
        n = ROW_NAMES.index(r) + 1
        for tx in (PAD - 14, PAD + BW + 14):
            o.append(f'<text x="{tx:.1f}" y="{y + 4:.1f}" class="axis">{n}</text>')
    for c in range(1, COLS + 1):
        for r in ROW_NAMES:
            x, y = xy(f"{c}{r}")
            o.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="4.6" class="pad"/>')
    if not bottom:
        # GND bare wires lie on the bottom; drawn dashed as seen through the board.
        for net, path in b.bare:
            if net == "GND":
                pts = " ".join(f"{x:.1f},{y:.1f}" for x, y in map(xy, path))
                o.append(f'<polyline points="{pts}" class="gnd-under"/>')
        o.extend(draw_parts(b, xy))
        for h, net in b.pins.items():
            if net == "GND":
                x, y = xy(h)
                o.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="7.5" class="gnd-ring"/>')
                o.append(f'<line x1="{x - 3.5:.1f}" y1="{y:.1f}" x2="{x + 3.5:.1f}" y2="{y:.1f}" class="gnd-bar"/>')
    else:
        for part in b.parts:
            if part["kind"] == "idc":
                o.extend(idc_housing(part, xy, False))
        for net, path in b.bare:
            pts = " ".join(f"{x:.1f},{y:.1f}" for x, y in map(xy, path))
            o.append(f'<polyline points="{pts}" class="bare"/>')
            o.append(f'<polyline points="{pts}" class="bare-core" style="stroke:{net_colour(net)}"/>')
        for h, net in b.pins.items():
            x, y = xy(h)
            cls = "pin nc" if net.startswith("NC") else "pin"
            o.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="6" class="{cls}" style="stroke:{net_colour(net)}"/>')
        for net, a, c in b.insulated:
            (x1, y1), (x2, y2) = xy(a), xy(c)
            mx, my = (x1 + x2) / 2, (y1 + y2) / 2
            dx, dy = x2 - x1, y2 - y1
            bend = 0.12
            qx, qy = mx - dy * bend, my + dx * bend
            o.append(f'<path d="M{x1:.1f},{y1:.1f} Q{qx:.1f},{qy:.1f} {x2:.1f},{y2:.1f}" class="ins" '
                     f'style="stroke:{net_colour(net)}"/>')
    o.append("</svg>")
    return "\n".join(o)


def idc_housing(p: dict, xy, solid: bool) -> list[str]:
    """Box header body with its key notch on the odd-row wall and a "1" at pin 1;
    `solid` draws the body (parts side), otherwise a dashed outline seen through
    the board from the bottom."""
    n, pts = p["n"], [xy(h) for h in p["pins"]]
    L, Wd = (2.54 * n / 2 + 10.16) * MM, 8.85 * MM
    cx, cy = sum(x for x, _ in pts) / len(pts), sum(y for _, y in pts) / len(pts)
    odd_y = xy(p["pin1"])[1]
    side = -1 if odd_y < cy else 1  # odd-row wall: up in the top view, down in the bottom view
    wall = cy + side * Wd / 2
    o = [f'<rect x="{cx - L / 2:.1f}" y="{cy - Wd / 2:.1f}" width="{L:.1f}" height="{Wd:.1f}" '
         f'class="{"body" if solid else "idc-ghost"}"/>']
    nw, nh = 4.1 * MM, 2.2 * MM
    o.append(f'<rect x="{cx - nw / 2:.1f}" y="{wall - nh / 2:.1f}" width="{nw:.1f}" height="{nh:.1f}" class="idc-key"/>')
    o.append(f'<text x="{cx:.1f}" y="{wall - side * (nh / 2 + 4) + (4 if side < 0 else 0):.1f}" '
             f'class="idc-key-t">wycięcie</text>')
    if solid:
        o.append(f'<text x="{cx:.1f}" y="{cy - side * (Wd / 2 - 13):.1f}" class="on-body">{p["ref"]} IDC-{n}</text>')
    x1, y1 = xy(p["pin1"])
    o.append(f'<text x="{x1 + 15:.1f}" y="{y1 + 5:.1f}" class="idc-one">1</text>')
    return o


def draw_parts(b: Board, xy) -> list[str]:
    o = []
    for p in b.parts:
        holes = list(p["pins"])
        pts = [xy(h) for h in holes]
        xs, ys = [x for x, _ in pts], [y for _, y in pts]
        k = p["kind"]
        if k == "dip16":
            x0, x1, y0, y1 = min(xs) - 0.55 * P, max(xs) + 0.55 * P, min(ys) + 0.3 * P, max(ys) - 0.3 * P
            o.append(f'<rect x="{x0:.1f}" y="{y0:.1f}" width="{x1 - x0:.1f}" height="{y1 - y0:.1f}" class="body"/>')
            o.append(f'<path d="M{x0:.1f},{(y0 + y1) / 2 - 7:.1f} a7,7 0 0,1 0,14" class="notch"/>')
            o.append(f'<text x="{(x0 + x1) / 2:.1f}" y="{(y0 + y1) / 2 + 4:.1f}" class="on-body">{p["ref"]} 74HC595</text>')
        elif k == "idc":
            o.extend(idc_housing(p, xy, True))
        elif k == "kf301":
            x0, y0 = min(xs) - 0.95 * P, min(ys) - 0.9 * P
            o.append(f'<rect x="{x0:.1f}" y="{y0:.1f}" width="{1.95 * P:.1f}" height="{max(ys) - min(ys) + 1.8 * P:.1f}" class="kf"/>')
        elif k == "to92":
            o.append(f'<path d="M{min(xs) - 8:.1f},{ys[0] + 7:.1f} L{max(xs) + 8:.1f},{ys[0] + 7:.1f} '
                     f'A{1.1 * P:.1f},{1.1 * P:.1f} 0 0,0 {min(xs) - 8:.1f},{ys[0] + 7:.1f} Z" class="body"/>')
        elif k == "cap":
            o.append(f'<rect x="{min(xs) - 8:.1f}" y="{ys[0] - 7:.1f}" width="{max(xs) - min(xs) + 16:.1f}" height="14" rx="7" class="cap"/>')
        elif k == "res":
            o.append(f'<rect x="{xs[0] - 6:.1f}" y="{min(ys) - 6:.1f}" width="12" height="{max(ys) - min(ys) + 12:.1f}" rx="5" '
                     f'class="{"res100" if p["value"].startswith("100") else "res"}"/>')
        elif k.startswith("led"):
            cx, cy = sum(xs) / 2, sum(ys) / 2
            colour = "#ff3b30" if "czerwona" in p["value"] else "#39d353"
            o.append(f'<circle cx="{cx:.1f}" cy="{cy:.1f}" r="{2.9 * MM:.1f}" fill="{colour}" class="led"/>')
        for i, (h, (x, y)) in enumerate(zip(holes, pts)):
            square = (k == "idc" and h == p["pin1"]) or (k == "kf301" and i == 0) or (k.startswith("led") and i == 0) or (
                k == "dip16" and h == f"{p['col']}{p['bottom']}")
            if square:
                o.append(f'<rect x="{x - 5:.1f}" y="{y - 5:.1f}" width="10" height="10" class="lead p1"/>')
            else:
                o.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="5" class="lead"/>')
        label = p.get("label") or p["ref"]
        if k not in ("dip16", "idc"):
            lx, ly = sum(xs) / len(xs), max(ys) + (2.9 * MM + 12 if k.startswith("led") else 18)
            if k == "led_v":
                ly = max(ys) + 2.9 * MM - 4
            if k == "led_h" and min(ys) > 400:
                ly = min(ys) - 2.9 * MM - 4
            o.append(f'<text x="{lx:.1f}" y="{ly:.1f}" class="ref">{label}</text>')
    return o


# ---------------------------------------------------------------- page
def rows_table(b: Board) -> str:
    out = ['<table><thead><tr><th>Element</th><th>Wartość</th><th>Pola (pin → sieć)</th></tr></thead><tbody>']
    for p in b.parts:
        pins = ", ".join(f"<b>{show(h)}</b> {html.escape(net_name(n))}" for h, n in p["pins"].items())
        out.append(f'<tr><td>{p["ref"]}</td><td>{html.escape(p["value"])}</td><td class="mono">{pins}</td></tr>')
    out.append("</tbody></table>")
    return "\n".join(out)


def net_name(net: str) -> str:
    if net.startswith("NC"):
        return "wolny"
    if net.startswith("LED"):
        return "wyjście " + net[3:]
    if net.startswith("A") and net[1:].isdigit():
        return "anoda " + net[1:]
    return {"OE": "/OE", "OE_OUT": "/OE→taśma", "DATA_U1": "QH′", "DATA_OUT": "DATA→taśma",
            "CLK_OUT": "CLK→taśma", "LATCH_OUT": "LATCH→taśma"}.get(net, net)


def wires_list(b: Board) -> str:
    out = ['<ol class="wires">']
    for net, path in b.bare:
        out.append(f'<li><span class="sw" style="background:{net_colour(net)}"></span><b>goły</b> '
                   f'{html.escape(net_name(net))}: <span class="mono">{" – ".join(map(show, path))}</span></li>')
    out.append("</ol>")
    return "\n".join(out)


def jumpers_list(b: Board) -> str:
    out = ['<ol class="wires">']
    for net, a, c in b.insulated:
        out.append(f'<li><span class="sw" style="background:{net_colour(net)}"></span><b>izolowany</b> '
                   f'{html.escape(net_name(net))}: <span class="mono">{show(a)} → {show(c)}</span></li>')
    out.append("</ol>")
    return "\n".join(out)


CSS = """
:root{color-scheme:light dark;--bg:light-dark(#fff,#0f1110);--ink:light-dark(#111,#ecece8);--mute:light-dark(#5c5f5d,#a3a7a4);
--line:light-dark(#d9dbd8,#2c302d);--panel:light-dark(#f3f4f1,#181b19);--now:#ff5a1f;--p1:#1e88ff}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--ink);font:16px/1.55 Archivo,system-ui,sans-serif}
main{max-width:1060px;margin:0 auto;padding:28px 20px 80px}h1{font-size:30px;margin:0 0 6px}h2{font-size:23px;margin:44px 0 8px;
border-top:2px solid var(--ink);padding-top:14px}h3{font-size:18px;margin:26px 0 6px}.lead-in{color:var(--mute);margin:0 0 18px}
.warn{border-left:5px solid var(--now);background:var(--panel);padding:10px 14px;margin:14px 0}
table{border-collapse:collapse;width:100%;font-size:14px;margin:8px 0}th,td{border-bottom:1px solid var(--line);text-align:left;
padding:5px 8px;vertical-align:top}.mono{font-family:ui-monospace,Menlo,monospace;font-size:13px}
.views{display:grid;grid-template-columns:1fr;gap:18px}.view{background:var(--panel);padding:10px;border-radius:6px}
.view h4{margin:0 0 6px;font-size:15px}svg{width:100%;height:auto;display:block}
.pcb{fill:#2f7d4f;stroke:#1d4d31;stroke-width:2}.mount{fill:var(--bg);stroke:#1d4d31}.pad{fill:#d8a657;stroke:#9c7630;stroke-width:.6}
.axis{font-size:10px;fill:var(--mute);text-anchor:middle;font-family:ui-monospace,Menlo,monospace}
.body{fill:#151515;stroke:#000;stroke-width:1.5}.notch{fill:#666}.on-body{fill:#fff;font-size:11px;font-weight:700;text-anchor:middle}
.kf{fill:#2a6fdb;stroke:#000;stroke-width:1.5}.cap{fill:#e8b04a;stroke:#000}.res{fill:#c9b18a;stroke:#000}.res100{fill:#9fc5e8;stroke:#000}
.led{stroke:#000;stroke-width:1.5;fill-opacity:.85}.lead{fill:#c8c8c8;stroke:#000;stroke-width:1}.p1{fill:var(--p1)}
.ref{font-size:10.5px;font-weight:700;fill:#fff;text-anchor:middle;paint-order:stroke;stroke:#1d4d31;stroke-width:3px}
.bare{fill:none;stroke:#e9e9e9;stroke-width:7;stroke-linecap:round;stroke-linejoin:round}
.bare-core{fill:none;stroke-width:2.6;stroke-linecap:round;stroke-linejoin:round}
.pin{fill:#e9e9e9;stroke-width:3}.pin.nc{stroke:#999!important;fill:none;stroke-dasharray:2 2}
.gnd-under{fill:none;stroke:#000;stroke-width:3;stroke-dasharray:6 4;stroke-linecap:round;stroke-linejoin:round;opacity:.55}
.gnd-ring{fill:none;stroke:#000;stroke-width:3}.gnd-bar{stroke:#000;stroke-width:2.2}
.idc-ghost{fill:none;stroke:#fff;stroke-width:2;stroke-dasharray:6 4;opacity:.8}
.idc-key{fill:#ff5a1f;stroke:#000;stroke-width:1.5}.idc-key-t{font:700 10px system-ui,sans-serif;fill:#fff;text-anchor:middle;paint-order:stroke;stroke:#000;stroke-width:3px}
.idc-one{font:800 15px system-ui,sans-serif;fill:#ff5a1f;text-anchor:middle;paint-order:stroke;stroke:#000;stroke-width:3.5px}
.ins{fill:none;stroke-width:2.8;stroke-linecap:round;opacity:.9}
.wires{columns:2 420px;font-size:14px;padding-left:22px}.wires li{break-inside:avoid;margin:2px 0}
.sw{display:inline-block;width:12px;height:12px;border-radius:2px;margin-right:5px;vertical-align:-1px;border:1px solid #000}
.legend{display:flex;flex-wrap:wrap;gap:6px 16px;font-size:14px;margin:6px 0}
ol.steps li{margin:4px 0}
@media print{h2{break-before:page}.view{break-inside:avoid}}
"""


def legend() -> str:
    items = "".join(f'<span><span class="sw" style="background:{c}"></span>{n}</span>' for c, n in NET_STYLE.values())
    return (f'<div class="legend">{items}<span><span class="sw" style="background:#2e7d32"></span>wyjścia 595 i anody diod</span>'
            '<span>gruba jasna linia = goły drut, cienka łukowa = przewód izolowany</span></div>')


def board_section(b: Board, number: int) -> str:
    return f"""
<h2>{number}. {html.escape(b.title)} ({html.escape(b.place)})</h2>
<div class="views">
<div class="view"><h4>Od strony elementów: tu wkładasz elementy</h4>{svg_board(b, False)}</div>
</div>
<h3>Elementy i ich pola</h3>
<p>Niebieski kwadrat to pin 1 układu i gniazda, anoda diody (dłuższa nóżka) albo +5 V zacisku. <b>Gruby czarny pierścień z kreską to pin masy (GND).</b> Czarna przerywana linia to goły drut masy od spodu, pokazany tak, jakby płytka była przezroczysta.</p>
{rows_table(b)}
"""


def wiring_section(b: Board, number: int) -> str:
    return f"""
<h2>{number}. {html.escape(b.title)}: połączenia od spodu</h2>
<p>Widok od spodu: odwróć płytkę przez dłuższą krawędź (górną krawędź do siebie). Kolumny zostają
A–X od lewej do prawej, a rzędy są odwrócone: 1 u góry, 18 na dole.</p>
{legend()}
<div class="view"><h4>Od spodu: tu lutujesz druty</h4>{svg_board(b, True)}</div>
<h3>Krok A: gołe druty (w tej kolejności)</h3>
<p>Prowadź po polach podanych w kolejności i lutuj w każdym polu, przez które przechodzi drut. Pola obok,
których nie ma na liście, muszą zostać czyste.</p>
{wires_list(b)}
<h3>Krok B: przewody izolowane</h3>
<p>Cienki przewód w izolacji (np. kynar 30 AWG albo żyła z taśmy). Odizoluj 2–3 mm, przylutuj do nóżki
elementu albo pola od spodu. Przewody mogą krzyżować gołe druty, bo mają izolację.</p>
{jumpers_list(b)}
"""


def page(hdd: Board, lsm: Board) -> str:
    return f"""<!DOCTYPE html>
<html lang="pl">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Surrklank: płytki LED aktuatorów</title>
<link href="https://fonts.googleapis.com/css2?family=Archivo:wdth,wght@100..125,400..800&display=swap" rel="stylesheet">
<style>{CSS}</style>
</head>
<body><main>
<h1>Płytki LED aktuatorów: lutowanie i mostkowanie</h1>
<p class="lead-in">Dwie płytki uniwersalne 50 × 70 mm (24 kolumny × 18 rzędów, pola osobne, dwustronne).
Współrzędne pól to nadruk na płytce: litera kolumny A–X (wzdłuż dłuższej krawędzi) i numer rzędu 1–18
(wzdłuż krótszej), np. <b>I10</b>. Trzymaj płytkę dłuższą krawędzią poziomo, z literą A po lewej i rzędem 1 na dole.
Wygenerowane przez <span class="mono">hardware/tools/led_boards_guide.py</span>; skrypt sprawdza, że żadne pole
nie łączy dwóch sieci.</p>

<h2>1. Co budujesz</h2>
<ul>
<li><b>Płytka 1 (HDD)</b> stoi pod obudową magnetowidu. Dostaje taśmę IDC-16 z wyjścia OUT (J2) ostatniego modułu
aktuatorów i +5 V z zasilacza ATX, robi 3,3 V na MCP1700 i zasila nim obie płytki. 8 czerwonych diod to mostki
modułu aktuatorów 2 (HDD 1–4 teraz, 5–8 na przyszłość).</li>
<li><b>Płytka 2 (LSM)</b> leży na środku obudowy magnetowidu. Dostaje tylko taśmę IDC-10 (ok. 35 cm) z płytki 1.
4 zielone diody w rogach to LSM 1–4.</li>
<li>Łańcuch danych: moduł aktuatorów → 595 płytki 1 → 595 płytki 2. Płytki są zawsze na końcu łańcucha.
Diody pokazują to, co wysyła firmware, a nie prąd w cewce.</li>
</ul>
<div class="warn">Podłączaj i rozłączaj taśmy oraz zasilanie tylko przy wyłączonym ATX. Nie podłączaj płytek, dopóki
nie przejdą sprawdzenia miernikiem z rozdziału 7.</div>

<h3>Części</h3>
<table><thead><tr><th>Część</th><th>Płytka 1</th><th>Płytka 2</th></tr></thead><tbody>
<tr><td>74HC595 DIP-16 (zalecana podstawka DIP-16)</td><td>1</td><td>1</td></tr>
<tr><td>Gniazdo IDC 2×8 z obudową (box header)</td><td>1</td><td>–</td></tr>
<tr><td>Gniazdo IDC 2×5 z obudową</td><td>1</td><td>1</td></tr>
<tr><td>MCP1700-3302E/TO</td><td>1</td><td>–</td></tr>
<tr><td>Zacisk KF301 2-pin, raster 5,08 mm</td><td>1</td><td>–</td></tr>
<tr><td>Kondensator ceramiczny 1 µF</td><td>2</td><td>–</td></tr>
<tr><td>Kondensator ceramiczny 100 nF</td><td>1</td><td>1</td></tr>
<tr><td>Rezystor 470 Ω (diody)</td><td>8</td><td>–</td></tr>
<tr><td>Rezystor 100 Ω (wyjście na taśmę)</td><td>4</td><td>–</td></tr>
<tr><td>Dioda 5 mm</td><td>8 czerwonych</td><td>4 zielone</td></tr>
<tr><td>Taśma 10-żyłowa ok. 35 cm i 2 wtyki IDC-10</td><td colspan="2">1 komplet</td></tr>
<tr><td>Goły drut cynowany (np. obcięte nóżki rezystorów) i cienki przewód izolowany</td><td colspan="2">wg potrzeby</td></tr>
</tbody></table>
<p>Czerwone diody (płytka 1): zmierzone Vf ≈ 1,8 V, przy 3,3 V i 470 Ω płynie ok. 3 mA na diodę; 330 Ω świeciło za jasno.
Zielone diody (płytka 2) są bez rezystorów: wyjście 595 idzie mostkiem z drutu prosto na anodę.</p>

{board_section(hdd, 2)}
{board_section(lsm, 3)}

<h2>4. Kolejność lutowania elementów</h2>
<ol class="steps">
<li>Rezystory (stoją pionowo: korpus nad górnym polem, nóżka zagięta w dół do dolnego). Na płytce 1 niebieskie
to 100 Ω, pozostałe 470 Ω. Płytka 2 nie ma rezystorów: w ich miejscu mostek z drutu.</li>
<li>Kondensatory 100 nF i 1 µF.</li>
<li>Podstawki DIP-16 wycięciem w lewo (pin 1 w lewym dolnym rogu, na polu z niebieskim kwadratem). Układów
jeszcze nie wkładaj.</li>
<li>MCP1700 płaską stroną do przodu płytki (do dolnej krawędzi, rzędu 1). Kolejność nóżek od lewej patrząc na płaską stronę:
GND, VIN, VOUT. Porównaj z kartą katalogową swojej sztuki przed lutowaniem.</li>
<li>Gniazda IDC: <b>wycięcie w obudowie do krawędzi płytki</b> (rząd 18), trójkąt pin 1 na obudowie przy polu z
niebieskim kwadratem, czyli przy <b>prawym</b> końcu rzędu 17. Nieparzyste piny w rzędzie 17 (od prawej: 1, 3, 5…),
parzyste (masa) w rzędzie 16.</li>
<li>Zacisk KF301 otworami na przewody do lewej krawędzi; +5 V na {show("2M")}, GND na {show("2K")}.</li>
<li>Diody na końcu, dłuższą nóżką (anoda) w pole z kwadratem. Wysokość diod dopasuj do obudowy, bo ich pozycje
są stałe.</li>
</ol>
<p>Nóżek nie obcinaj od razu tam, gdzie zaczyna się goły drut: można je zagiąć wzdłuż ścieżki i użyć jako drutu.</p>

{wiring_section(hdd, 5)}
{wiring_section(lsm, 6)}

<h2>7. Sprawdzenie przed włączeniem</h2>
<h3>Miernikiem, bez zasilania, bez układów 595 w podstawkach</h3>
<table><thead><tr><th>Płytka</th><th>Gdzie</th><th>Ma być</th></tr></thead><tbody>
<tr><td>1</td><td>{show("2M")} (+5 V) ↔ {show("2K")} (GND)</td><td>brak zwarcia (rośnie przez kondensator)</td></tr>
<tr><td>1</td><td>{show("6L")} (3,3 V) ↔ {show("4L")} (GND)</td><td>brak zwarcia</td></tr>
<tr><td>1</td><td>J3 pin 1 ({show("21Q")}) ↔ podstawka U1 pin 16 ({show("9M")})</td><td>~0 Ω</td></tr>
<tr><td>1</td><td>J1 pin 1, 3, 5, 7 ↔ U1 pin 14, 11, 12, 13</td><td>~0 Ω każdy</td></tr>
<tr><td>1</td><td>CLK: J1 pin 3 ({show("8Q")}) ↔ J3 pin 7 ({show("18Q")})</td><td>~100 Ω (przez R10); tak samo LATCH {show("7Q")}↔{show("19Q")} i /OE {show("6Q")}↔{show("20Q")}</td></tr>
<tr><td>1</td><td>sąsiednie pola wzdłuż gołych drutów</td><td>brak zwarć do innych sieci</td></tr>
<tr><td>2</td><td>J1 pin 1 ({show("15Q")}) ↔ J1 pin 2 ({show("15P")})</td><td>brak zwarcia</td></tr>
<tr><td>2</td><td>J1 pin 9, 7, 5, 3 ↔ U1 pin 14, 11, 12, 13</td><td>~0 Ω każdy</td></tr>
<tr><td>taśma</td><td>pin 1 ↔ pin 1, … pin 10 ↔ pin 10 między wtykami</td><td>~0 Ω, bez zamian</td></tr>
</tbody></table>
<h3>Z zasilaniem, tylko płytka 1</h3>
<ol class="steps">
<li>Podłącz tylko +5 V i GND do KF301 (bez taśm, bez układów). Zmierz {show("6L")} ↔ {show("4L")}: ok. 3,3 V. Jeśli jest 5 V albo
0 V, sprawdź kolejność nóżek MCP1700.</li>
<li>Zmierz 3,3 V na podstawce U1 pin 16 i na J3 pin 1.</li>
<li>Wyłącz, włóż oba 595 wycięciem w lewo, połącz taśmą IDC-10 płytkę 2, taśmą IDC-16 wyjście OUT (J2)
ostatniego modułu aktuatorów. Dopiero teraz ATX ON.</li>
</ol>
<p>Firmware zapali diody, gdy dostanie obsługę tych płytek: zielona świeci, gdy gra jej LSM, czerwona, gdy jej
mostek modułu 2 jest wysterowany; test „biegnące światło” sprawdzi każdą diodę i taśmę.</p>
</main></body></html>
"""


def main() -> None:
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "assembly" / "surrklank-led-boards.html"
    hdd, lsm = board_hdd(), board_lsm()
    hdd.check()
    lsm.check()
    out.write_text(page(hdd, lsm), encoding="utf-8")
    print(out)


if __name__ == "__main__":
    main()
