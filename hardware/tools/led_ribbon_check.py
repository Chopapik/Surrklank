#!/usr/bin/env python3
"""Write the ribbon check between actuator module OUT (J2) and the HDD LED board.

Probe points on the module come from the module's KiCad board file, so the page
follows the real pad positions; the LED board side comes from
led_boards_guide.py. Test 1 measures the ribbon alone (module J2 pad to LED
board hole, ~0 ohm), test 2 from the module's own signal source through its
33 ohm output resistor to the LED board's 74HC595 pin, test 3 checks that
neighbouring ribbon wires do not touch.

Usage: python3 hardware/tools/led_ribbon_check.py [output.html]
"""
from __future__ import annotations

import html
import math
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from led_boards_guide import CSS, board_hdd, draw_parts  # noqa: E402
from led_boards_steps import base_svg, xy  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
MODULE_PCB = ROOT / "actuator-module" / "surrklank-actuator-module.kicad_pcb"

# (signal, module J2 pin, module source point, LED board hole, LED board U1 pin hole, U1 pin)
SIGNALS = [
    ("DATA", 1, ("J11", "5", "SR_LAST: QH′ ostatniego 595 (U4 pin 9)"), "I17", "K13", 14),
    ("CLK", 3, ("J11", "3", "B_CLK"), "H17", "N13", 11),
    ("LATCH", 5, ("J11", "4", "B_LATCH"), "G17", "M13", 12),
    ("/OE", 7, ("U4", "13", "/OE wszystkich 595, mała nóżka SOIC: ostrożnie, bez zwierania sąsiadów"), "F17", "L13", 13),
]


def footprints(text: str) -> list[dict]:
    out = []
    for fp in re.split(r"\n\t\(footprint ", text)[1:]:
        ref = re.search(r'\(property "Reference" "([^"]+)"', fp)[1]
        x, y, rot = re.search(r"\(at ([-\d.]+) ([-\d.]+)(?: ([-\d.]+))?\)", fp).groups()
        x, y, a = float(x), float(y), math.radians(float(rot or 0))
        pads = {}
        for m in re.finditer(r'\(pad "([^"]*)" (\w+) (\w+)\s*\(at ([-\d.]+) ([-\d.]+)', fp):
            px, py = float(m[4]), float(m[5])
            # KiCad: positive angle turns counter-clockwise on screen (y down).
            pads[m[1]] = (x + px * math.cos(a) + py * math.sin(a), y - px * math.sin(a) + py * math.cos(a), m[3])
        if pads:
            out.append({"ref": ref, "pads": pads})
    return out


def module_svg(fps: list[dict], bottom: bool, crop: tuple | None = None) -> str:
    """Top view, or the bottom view flipped over the long edge (y mirrored);
    `crop` (x0, y0, x1, y1 in mm) enlarges one area."""
    x0, y0, x1, y1, k, m = 100.0, 100.0, 220.0, 180.0, 7.0, 16
    if crop:
        x0, y0, x1, y1 = crop
        k = 900 / (x1 - x0)

    def p(x, y):
        return m + (x - x0) * k, m + ((y1 - y if bottom else y - y0)) * k

    W, H = (x1 - x0) * k + 2 * m, (y1 - y0) * k + 2 * m
    o = [f'<svg viewBox="0 0 {W:.0f} {H:.0f}" role="img" aria-label="moduł aktuatorów {"od spodu" if bottom else "od góry"}">',
         f'<rect x="{m}" y="{m}" width="{(x1 - x0) * k:.0f}" height="{(y1 - y0) * k:.0f}" rx="6" class="pcb"/>']
    show = {"J2", "J11", "RN3", "RN4", "U4", "J1"}
    for f in fps:
        pts = [p(px, py) for px, py, _ in f["pads"].values()]
        xs, ys = [a for a, _ in pts], [b for _, b in pts]
        hot = f["ref"] in show
        o.append(f'<rect x="{min(xs) - 9:.1f}" y="{min(ys) - 9:.1f}" width="{max(xs) - min(xs) + 18:.1f}" '
                 f'height="{max(ys) - min(ys) + 18:.1f}" rx="3" class="{"fp hot" if hot else "fp"}"/>')
        if hot or f["ref"].startswith(("U", "M")):
            o.append(f'<text x="{(min(xs) + max(xs)) / 2:.1f}" y="{min(ys) - 13:.1f}" class="fpl">{f["ref"]}</text>')
    marks = {("J2", str(pin)): (sig, str(pin)) for sig, pin, *_ in SIGNALS}
    marks.update({(src[0], src[1]): (sig, src[1]) for sig, _, src, *_ in SIGNALS})
    for f in fps:
        if f["ref"] not in ("J2", "J11", "U4"):
            continue
        for num, (px, py, shape) in f["pads"].items():
            x, y = p(px, py)
            sig = marks.get((f["ref"], num))
            if f["ref"] == "U4" and not sig:
                continue
            cls = "pd sq" if shape == "rect" or shape == "roundrect" and num == "1" else "pd"
            if sig:
                o.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="11" class="ring {sig[0].strip("/").lower()}"/>')
            o.append(f'<rect x="{x - 4.5:.1f}" y="{y - 4.5:.1f}" width="9" height="9" class="pd sq"/>' if "sq" in cls
                     else f'<circle cx="{x:.1f}" cy="{y:.1f}" r="4.5" class="pd"/>')
            if f["ref"] != "U4":
                dx = 14 if f["ref"] == "J2" and int(num) % 2 == 0 else -14
                dy = 18 if f["ref"] == "J11" else 4
                o.append(f'<text x="{x + (0 if f["ref"] == "J11" else dx):.1f}" y="{y + dy:.1f}" class="pn">{num}</text>')
    o.append("</svg>")
    return "".join(o)


def led_svg() -> str:
    b = board_hdd()
    rings = []
    for sig, _, _, hole_j, hole_u, _ in SIGNALS:
        for h in (hole_j, hole_u):
            c = ord(h[0]) - 64
            key = f"{c}{'ABCDEFGHIJKLMNOPQR'[int(h[1:]) - 1]}"
            x, y = xy(key, False)
            rings.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="11" class="ring {sig.strip("/").lower()}"/>'
                         )
    return base_svg(b, False).replace("{overlay}", "".join(draw_parts(b, lambda h: xy(h, False))) + "".join(rings))


STYLE = CSS + """
body{font-size:18px}main{max-width:1100px}
.fp{fill:#1d5a39;stroke:#0c2c1b}.fp.hot{fill:#244a33;stroke:#fff;stroke-width:1.5}
.fpl{font:700 12px system-ui,sans-serif;fill:#fff;text-anchor:middle}
.pd{fill:#d8a657;stroke:#6b4f1f}.pn{font:800 13px ui-monospace,Menlo,monospace;fill:#fff;text-anchor:middle;paint-order:stroke;stroke:#000;stroke-width:3px}
.pn.led{font-size:11px}
.sw-data{background:#1e88ff}.sw-clk{background:#c77dff}.sw-latch{background:#00d1b2}.sw-oe{background:#ffb300}
.ring{fill:none;stroke-width:4}.data{stroke:#1e88ff}.clk{stroke:#c77dff}.latch{stroke:#00d1b2}.oe{stroke:#ffb300}
td.n{font-weight:800;font-size:20px}.sig{font-weight:800}
.check{width:1.4em;height:1.4em}
"""


def page(fps: list[dict]) -> str:
    def row(sig, a, b, want):
        cls = sig.strip("/").lower()
        return (f'<tr><td><input type="checkbox" class="check"></td><td class="sig"><span class="sw sw-{cls}"></span>'
                f'{html.escape(sig)}</td><td>{a}</td><td>{b}</td><td>{want}</td></tr>')
    t1 = "".join(row(s, f"J2 pin <b>{pin}</b> (lut od spodu)", f"<b>{hj}</b>", "piszczy, ok. 0 Ω") for s, pin, _, hj, _, _ in SIGNALS)
    t2 = "".join(row(s, f"{src[0]} pin <b>{src[1]}</b><br><span class='hint'>{html.escape(src[2])}</span>",
                     f"<b>{hu}</b> (U1 pin {up})", "ok. 33 Ω (omomierz)") for s, _, src, _, hu, up in SIGNALS)
    pairs = [("I17", "H17"), ("H17", "G17"), ("G17", "F17"), ("F17", "E17")]
    t3 = "".join(f'<tr><td><input type="checkbox" class="check"></td><td colspan="2"><b>{a}</b> ↔ <b>{b}</b></td>'
                 f'<td>sąsiednie żyły taśmy</td><td>cisza</td></tr>' for a, b in pairs)
    head = "<thead><tr><th></th><th>Sygnał</th><th>Moduł aktuatorów 1</th><th>Płytka LED HDD</th><th>Ma być</th></tr></thead>"
    return f"""<!DOCTYPE html>
<html lang="pl"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Surrklank: taśma moduł → płytka LED HDD</title><style>{STYLE}</style></head>
<body><main>
<h1>Taśma IDC-16: moduł aktuatorów → płytka LED HDD</h1>
<p class="lead-in">ATX wyłączony. Taśma wpięta w J2 (OUT) modułu 1 i w J1 płytki HDD. Kolory kółek na rysunkach = kolory w tabelach.</p>

<h2>Test 1: sama taśma (piszczyk)</h2>
<p>Jedna sonda na lut pinu J2 od spodu modułu (kwadratowy pad = pin 1), druga na pole płytki HDD.
Brak pisku = żyła przerwana albo wtyk zaciśnięty krzywo.</p>
<table>{head}<tbody>{t1}</tbody></table>

<h2>Test 2: od źródła sygnału na module do nóżki 595 na płytce HDD</h2>
<p>Po drodze jest rezystor 33 Ω na module (RN3 albo RN4), więc piszczyk może milczeć: przełącz na omomierz 200 Ω.
J11 to złącze testowe modułu (pin 1 kwadratowy = 3,3 V, pin 6 = GND).</p>
<table>{head}<tbody>{t2}</tbody></table>

<h2>Test 3: sąsiednie żyły się nie stykają</h2>
<table>{head}<tbody>{t3}</tbody></table>

<h2>Gdzie to jest</h2>
<h3>Moduł aktuatorów od spodu, prawa część (tu lutujesz sondę na J2)</h3><div class="view">{module_svg(fps, True, (168, 100, 220, 150))}</div>
<h3>Moduł aktuatorów od góry, prawa część (J11, U4)</h3><div class="view">{module_svg(fps, False, (168, 100, 220, 150))}</div>
<h3>Cały moduł od góry</h3><div class="view">{module_svg(fps, False)}</div>
<h3>Płytka LED HDD od góry</h3><div class="view">{led_svg()}</div>
<p class="hint">Wygenerowane przez <span class="mono">hardware/tools/led_ribbon_check.py</span> z
<span class="mono">hardware/actuator-module/surrklank-actuator-module.kicad_pcb</span> i danych płytek LED.</p>
</main></body></html>
"""


def main() -> None:
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "assembly" / "surrklank-led-ribbon-check.html"
    fps = footprints(MODULE_PCB.read_text())
    out.write_text(page(fps), encoding="utf-8")
    print(out)


if __name__ == "__main__":
    main()
