#!/usr/bin/env python3
"""Write the one-step-per-screen build and check guide for the LED perfboards.

Same board data as led_boards_guide.py (parts and wires are defined there once).
Each step shows one action, highlights only its holes on the drawing, and lists
the beeper checks that catch a mistake right after it is made: continuity along
the new connection and silence to every neighbouring hole of another net,
because solder bridges between neighbouring pads are the most common perfboard
fault. Progress is stored in the browser, so the page can be closed at any step.

Usage: python3 hardware/tools/led_boards_steps.py [output.html]
"""
from __future__ import annotations

import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from led_boards_guide import (  # noqa: E402
    BH, BW, COL_PRINT, COLS, CSS, MM, P, PAD, ROW_NAMES, ROWS, Board, board_hdd, board_lsm,
    draw_parts, hole, idc_housing, net_colour, net_name, show,
)

OX = PAD + (BW - (COLS - 1) * P) / 2
OY = PAD + (BH - (ROWS - 1) * P) / 2


def xy(h: str, bottom: bool) -> tuple[float, float]:
    c, r = hole(h)
    return OX + (c - 1) * P, OY + (r if bottom else ROWS - 1 - r) * P


def base_svg(b: Board, bottom: bool) -> str:
    """Board outline, axes and pads; the bottom view also shows every part lead."""
    W, H = BW + 2 * PAD, BH + 2 * PAD
    o = [f'<rect x="{PAD}" y="{PAD}" width="{BW:.1f}" height="{BH:.1f}" rx="5" class="pcb"/>']
    for c in range(1, COLS + 1):
        x, _ = xy(f"{c}A", bottom)
        for ty in (PAD + BH + 22, PAD - 10):
            o.append(f'<text x="{x:.1f}" y="{ty:.1f}" class="axis">{COL_PRINT[c - 1]}</text>')
    for r in ROW_NAMES:
        _, y = xy(f"1{r}", bottom)
        for tx in (PAD - 14, PAD + BW + 14):
            o.append(f'<text x="{tx:.1f}" y="{y + 4:.1f}" class="axis">{ROW_NAMES.index(r) + 1}</text>')
    for c in range(1, COLS + 1):
        for r in ROW_NAMES:
            x, y = xy(f"{c}{r}", bottom)
            o.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="4.6" class="pad"/>')
    if bottom:
        for h, net in b.pins.items():
            x, y = xy(h, True)
            o.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="5.5" class="pin-lead"/>')
        for p in b.parts:
            if p["kind"] == "idc":
                o.extend(idc_housing(p, lambda h: xy(h, True), False))
    return f'<svg viewBox="0 0 {W:.0f} {H:.0f}">' + "".join(o) + "{overlay}</svg>"


class OnePart:
    def __init__(self, parts):
        self.parts = parts


def bare_frag(net: str, path: list[str]) -> str:
    pts = " ".join("%.1f,%.1f" % xy(h, True) for h in path)
    return (f'<polyline points="{pts}" class="bare"/>'
            f'<polyline points="{pts}" class="bare-core" style="stroke:{net_colour(net)}"/>')


def jumper_frag(net: str, a: str, c: str) -> str:
    (x1, y1), (x2, y2) = xy(a, True), xy(c, True)
    qx, qy = (x1 + x2) / 2 - (y2 - y1) * 0.12, (y1 + y2) / 2 + (x2 - x1) * 0.12
    return (f'<path d="M{x1:.1f},{y1:.1f} Q{qx:.1f},{qy:.1f} {x2:.1f},{y2:.1f}" class="ins" '
            f'style="stroke:{net_colour(net)}"/>')


def final_nets(b: Board) -> dict[str, str]:
    nets = {h: n for h, n in b.pins.items() if not n.startswith("NC")}
    for net, path in b.bare:
        for h in path:
            nets[h] = net
    return nets


def silence_pairs(b: Board, holes: list[str], nets: dict[str, str]) -> list[tuple[str, str]]:
    """Neighbouring holes of another net: a beep between them is a solder bridge.
    The two leads of a resistor, capacitor or LED are left out, because a beeper
    can sound through the part itself; connector and IC pins stay in."""
    same_part = {}
    for p in b.parts:
        if p["kind"] in ("res", "cap", "led_v", "led_h"):
            for h in p["pins"]:
                same_part[h] = p["ref"]
    pairs, seen = [], set()
    for h in holes:
        if h not in nets:
            continue
        c, r = hole(h)
        for dc, dr in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            cc, rr = c + dc, r + dr
            if not (1 <= cc <= COLS and 0 <= rr < ROWS):
                continue
            n = f"{cc}{ROW_NAMES[rr]}"
            if n not in nets or nets[n] == nets[h]:
                continue
            if same_part.get(n) and same_part.get(n) == same_part.get(h):
                continue
            key = tuple(sorted((h, n)))
            if key not in seen:
                seen.add(key)
                pairs.append((h, n))
    return pairs


KIND_ORDER = ["res", "cap", "dip16", "to92", "idc", "kf301", "led_v", "led_h"]
PART_HINT = {
    "res": "Rezystor stoi pionowo: korpus nad górnym polem, druga nóżka zagięta w dół. Kierunek bez znaczenia.",
    "cap": "Ceramiczny: kierunek bez znaczenia. Elektrolit: pasek (minus) na pole masy (GND).",
    "dip16": "Najlepiej podstawka DIP-16. Wycięcie w lewo, pin 1 na niebieskim kwadracie. Układ włożysz na końcu.",
    "to92": "Nadruk (płaska strona) do dolnej krawędzi. Od lewej: GND, VIN, VOUT.",
    "idc": "Wycięcie w obudowie do krawędzi płytki (rząd 18). Trójkąt pin 1 przy niebieskim kwadracie: prawy koniec rzędu 17. Masa w rzędzie 16.",
    "kf301": "Otwory na przewody do lewej krawędzi płytki.",
    "led_v": "Dłuższa nóżka (anoda) w pole z niebieskim kwadratem. Wysokość dopasuj do obudowy.",
    "led_h": "Dłuższa nóżka (anoda) w pole z niebieskim kwadratem. Wysokość dopasuj do obudowy.",
}


def board_steps(b: Board) -> list[dict]:
    nets = final_nets(b)
    steps: list[dict] = []

    def add(view, phase, title, do, check, holes, frag="", beep=()):
        steps.append({"view": view, "phase": phase, "title": title, "do": do, "check": check,
                      "holes": [show(h) for h in holes],
                      "warn": [[show(a), show(c)] for a, c in silence_pairs(b, holes, nets)],
                      "beep": [[show(a), show(c)] for a, c in beep], "frag": frag})

    groups: dict[tuple[str, str], list[dict]] = {}
    for p in b.parts:
        value = p["value"].split(",")[0] if p["kind"] in ("res", "led_v", "led_h") else p["value"]
        groups.setdefault((p["kind"], value), []).append(p)
    for kind in KIND_ORDER:
        for (k, value), parts in groups.items():
            if k != kind:
                continue
            holes = [h for p in parts for h in p["pins"]]
            refs = ", ".join(p.get("label") or p["ref"] for p in parts)
            where = "; ".join(f'{p.get("label") or p["ref"]}: ' + " ".join(show(h) for h in p["pins"]) for p in parts)
            add("top", "Elementy", f"{value} ({len(parts)} szt.)" if len(parts) > 1 else f"{parts[0]['ref']}: {value}",
                [PART_HINT[kind], f"Pola: {where}.", "Przylutuj od spodu każdą nóżkę: mało cyny, 2–3 s na lut."],
                [f"Każdy lut błyszczący i stożkowy, nie kulka. Elementy: {refs}."],
                holes, "".join(draw_parts(OnePart(parts), lambda h: xy(h, False))))
    for net, path in b.bare:
        add("bottom", "Gołe druty", f"Goły drut: {net_name(net)}",
            [f"Pola po kolei: {' – '.join(show(h) for h in path)}.",
             "Drut leży na polach; lut w każdym polu na trasie. Pola obok muszą zostać czyste."],
            [f"Piszczy: {show(path[0])} ↔ {show(path[-1])}."], path, bare_frag(net, path),
            beep=[(path[0], path[-1])])
    for net, a, c in b.insulated:
        add("bottom", "Przewody izolowane", f"Przewód izolowany: {net_name(net)}",
            [f"Od {show(a)} do {show(c)}.", "Odizoluj 2–3 mm, przylutuj do lutu nóżki albo pola od spodu."],
            [f"Piszczy: {show(a)} ↔ {show(c)}."], [a, c], jumper_frag(net, a, c), beep=[(a, c)])
    return steps


def final_steps(key: str) -> list[dict]:
    def step(title, do, check, holes):
        return {"view": "bottom", "phase": "Sprawdzenie", "title": title, "do": do, "check": check,
                "holes": [show(h) for h in holes], "warn": [], "beep": [], "frag": ""}
    if key == "hdd":
        return [
            step("Zasilanie bez zwarć", ["Bez zasilania, bez taśm, bez układu 595 w podstawce. Omomierz."],
                 [f"{show('2M')} (+5 V) ↔ {show('2K')} (GND): nie ok. 0 Ω.",
                  f"{show('6L')} (3,3 V) ↔ {show('4L')} (GND): nie ok. 0 Ω.",
                  f"{show('2M')} (+5 V) ↔ {show('6L')} (3,3 V): nie ok. 0 Ω."], ["2M", "2K", "6L", "4L"]),
            step("Sygnały wejścia do 595", ["Bez zasilania, piszczyk."],
                 [f"/OE: {show('6Q')} ↔ {show('12M')} piszczy, {show('12M')} ↔ {show('12L')} (szyna 3,3 V) cisza.",
                  f"DATA: {show('9Q')} ↔ {show('11M')}; CLK: {show('8Q')} ↔ {show('14M')}; "
                  f"LATCH: {show('7Q')} ↔ {show('13M')}: każde piszczy."],
                 ["6Q", "12M", "12L", "9Q", "11M", "8Q", "14M", "7Q", "13M"]),
            step("Pierwsze zasilanie", ["Tylko +5 V i GND na zacisku. Bez taśm i bez 595."],
                 [f"{show('6L')} względem {show('4L')}: ok. 3,3 V. 0 V: stop, sprawdź C2 i nóżki MCP1700.",
                  f"Pin 16 podstawki ({show('9M')}) i J3 pin 1 ({show('21Q')}): 3,3 V."], ["6L", "4L", "9M", "21Q"]),
            step("Układ i taśmy", ["Wyłącz zasilanie. Włóż 595 wycięciem w lewo. Podłącz IDC-16 do OUT (J2) "
                                   "ostatniego modułu aktuatorów i IDC-10 do płytki LSM."],
                 ["ATX ON. Jeśli zasilacz się wyłącza: od razu OFF i odepnij taśmę IDC-10.",
                  f"/OE na {show('12M')}: ok. 0 V przy włączonym ATX."], ["12M"]),
        ]
    return [
        step("Zasilanie bez zwarć", ["Bez zasilania, bez taśmy, bez układu 595. Omomierz."],
             [f"J1 pin 1 ({show('15Q')}, 3,3 V) ↔ pin 2 ({show('15P')}, GND): nie ok. 0 Ω.",
              f"Pin 16 podstawki ({show('9K')}) ↔ pin 8 ({show('16H')}): nie ok. 0 Ω."], ["15Q", "15P", "9K", "16H"]),
        step("Sygnały wejścia do 595", ["Bez zasilania, piszczyk."],
             [f"/OE: {show('14Q')} ↔ {show('12K')} piszczy, {show('12K')} ↔ {show('12L')} (szyna 3,3 V) cisza.",
              f"DATA: {show('11Q')} ↔ {show('11K')}; CLK: {show('12Q')} ↔ {show('14K')}; "
              f"LATCH: {show('13Q')} ↔ {show('13K')}: każde piszczy."],
             ["14Q", "12K", "12L", "11Q", "11K", "12Q", "14K", "13Q", "13K"]),
        step("Taśma IDC-10", ["Taśma osobno, piszczyk między wtykami."],
             ["Pin 1 ↔ pin 1 … pin 10 ↔ pin 10: każdy piszczy, sąsiednie piny cisza. Czerwona żyła na pinie 1 po obu stronach."], []),
        step("Układ i test", ["Wyłącz zasilanie. Włóż 595 wycięciem w lewo. Podłącz taśmę z płytki HDD."],
             ["ATX ON, tryb serwisowy, „Test diod”: LSM1 → LSM4 po HDD1–8."], []),
    ]


STYLE = CSS + """
body{font-size:19px}main{max-width:1180px}
.tabs{display:flex;gap:8px;margin:10px 0}.tabs button,.nav button{font:inherit;padding:10px 16px;border:2px solid var(--ink);
background:var(--bg);color:var(--ink);border-radius:6px;cursor:pointer}.tabs button[aria-pressed=true]{background:var(--ink);color:var(--bg)}
.bar{height:12px;background:var(--line);border-radius:6px;overflow:hidden}.bar i{display:block;height:100%;background:var(--now)}
.card{display:grid;grid-template-columns:minmax(0,1.6fr) minmax(300px,1fr);gap:18px;margin-top:12px}
@media(max-width:900px){.card{grid-template-columns:1fr}}
.phase{font-size:14px;text-transform:uppercase;letter-spacing:.06em;color:var(--mute)}
.card h2{border:0;margin:2px 0 10px;padding:0;font-size:26px}.box{background:var(--panel);padding:12px 14px;border-radius:6px;margin:0 0 10px}
.box h3{margin:0 0 6px;font-size:16px;text-transform:uppercase;letter-spacing:.05em}.box ul{margin:0;padding-left:20px}
.silence li{font-family:ui-monospace,Menlo,monospace;font-size:16px}
.nav{display:flex;gap:10px;align-items:center;margin:12px 0}.nav .next{background:var(--ink);color:var(--bg);font-weight:700}
.hl{fill:none;stroke:#00e5ff;stroke-width:4}.warn{fill:none;stroke:#ff2d55;stroke-width:3;stroke-dasharray:4 3}
.done{opacity:.45}.pin-lead{fill:#c8c8c8;stroke:#555;stroke-width:1}
.rules li{margin:4px 0}details{margin:10px 0}
"""


def page(boards: dict[str, dict]) -> str:
    data = json.dumps(boards, ensure_ascii=False)
    return f"""<!DOCTYPE html>
<html lang="pl"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Surrklank: płytki LED krok po kroku</title><style>{STYLE}</style></head>
<body><main>
<h1>Płytki LED: krok po kroku</h1>
<details><summary><b>Zasady (przeczytaj raz)</b></summary>
<ol class="rules">
<li>Jeden krok na ekranie. Rób tylko to, co jest w ramce „Zrób”, potem tylko „Sprawdź”.</li>
<li>Po każdym kroku piszczyk (tryb ciągłości): „piszczy” musi piszczeć, lista „Cisza” musi milczeć.
Mostek cyny między sąsiednimi polami to najczęstsza usterka tej płytki.</li>
<li>Coś nie pasuje? Stop. Nie poprawiaj na ślepo: zapisz, co widzisz i co zmierzyłeś.</li>
<li>Mało cyny, topnik, 2–3 s na lut. Kulka zamiast stożka: odessij plecionką i zrób jeszcze raz.</li>
<li>Przerwa w każdej chwili: postęp zapisuje się sam w tej przeglądarce. Wracasz do pierwszego niezrobionego kroku.</li>
<li>Masz już zlutowaną płytkę? Przejdź kroki i rób tylko „Sprawdź”.</li>
</ol>
<p>Widok elementów: od góry, litery A–X od lewej, rząd 1 na dole. Widok przewodów: od spodu, płytka odwrócona przez
dłuższą krawędź, litery dalej od lewej, rząd 1 u góry. Turkusowe kółka: pola tego kroku. Czerwone przerywane: sąsiedzi,
z którymi nie może być połączenia.</p></details>
<div class="tabs" id="tabs"></div>
<div class="bar"><i id="bar"></i></div>
<div class="card">
<div><div id="view"></div></div>
<div><div class="phase" id="phase"></div><h2 id="title"></h2>
<div class="box"><h3>Zrób</h3><ul id="do"></ul></div>
<div class="box"><h3>Sprawdź</h3><ul id="check"></ul></div>
<div class="box" id="silencebox"><h3>Cisza (piszczyk nie może piszczeć)</h3><ul class="silence" id="silence"></ul></div>
<div class="nav"><button id="back">◀ Wstecz</button><button class="next" id="next">Zrobione i sprawdzone ▶</button></div>
<div id="count"></div>
</div></div>
<details><summary>Wszystkie kroki tej płytki</summary><ol id="list"></ol></details>
<p class="lead-in">Wygenerowane przez <span class="mono">hardware/tools/led_boards_steps.py</span> z tych samych danych co
<a href="surrklank-led-boards.html">pełny poradnik</a>.</p>
</main>
<script>
const BOARDS = {data};
// Progress lives in localStorage; a page without storage (data: preview) keeps it in memory.
const memory = {{}};
const store = {{
  get: (k) => {{ try {{ return localStorage.getItem(k); }} catch {{ return memory[k] ?? null; }} }},
  set: (k, v) => {{ try {{ localStorage.setItem(k, v); }} catch {{ memory[k] = v; }} }},
}};
let board = store.get('surrklank-led-board') || 'hdd';
const doneKey = () => 'surrklank-led-steps-' + board;
const done = () => JSON.parse(store.get(doneKey()) || '[]');
const firstOpen = () => {{ const d = done(); const s = BOARDS[board].steps; for (let i = 0; i < s.length; i++) if (!d.includes(i)) return i; return s.length - 1; }};
let current = firstOpen();
const $ = (id) => document.getElementById(id);
function li(list, items) {{ $(list).innerHTML = items.map((t) => '<li>' + t + '</li>').join(''); }}
function render() {{
  const B = BOARDS[board], s = B.steps[current], d = done();
  let overlay = '';
  B.steps.forEach((t, i) => {{ if (t.view === s.view && i < current && t.frag) overlay += '<g class="done">' + t.frag + '</g>'; }});
  overlay += s.frag;
  const pos = B.xy[s.view];
  for (const h of s.holes) {{ const p = pos[h]; if (p) overlay += `<circle cx="${{p[0]}}" cy="${{p[1]}}" r="10" class="hl"/>`; }}
  for (const [, n] of s.warn) {{ const p = pos[n]; if (p) overlay += `<circle cx="${{p[0]}}" cy="${{p[1]}}" r="9" class="warn"/>`; }}
  $('view').innerHTML = B.base[s.view].replace('{{overlay}}', overlay);
  $('phase').textContent = B.name + ' · ' + s.phase + ' · ' + (s.view === 'top' ? 'widok od góry' : 'widok od spodu');
  $('title').textContent = s.title;
  li('do', s.do); li('check', s.check);
  li('silence', s.warn.map(([a, b]) => a + ' ↔ ' + b));
  $('silencebox').style.display = s.warn.length ? '' : 'none';
  $('count').textContent = 'Krok ' + (current + 1) + ' z ' + B.steps.length + (d.includes(current) ? ' · zrobiony' : '');
  $('bar').style.width = (100 * d.length / B.steps.length) + '%';
  $('list').innerHTML = B.steps.map((t, i) => `<li><a href="#" data-i="${{i}}">${{d.includes(i) ? '✓ ' : ''}}${{t.title}}</a></li>`).join('');
  $('tabs').innerHTML = Object.keys(BOARDS).map((k) => `<button aria-pressed="${{k === board}}" data-b="${{k}}">${{BOARDS[k].name}}</button>`).join('');
}}
function go(i) {{ current = Math.max(0, Math.min(BOARDS[board].steps.length - 1, i)); render(); }}
$('next').onclick = () => {{ const d = done(); if (!d.includes(current)) d.push(current); store.set(doneKey(), JSON.stringify(d)); go(current + 1); }};
$('back').onclick = () => go(current - 1);
$('list').onclick = (e) => {{ const i = e.target.dataset.i; if (i !== undefined) {{ e.preventDefault(); go(+i); }} }};
$('tabs').onclick = (e) => {{ const b = e.target.dataset.b; if (b) {{ board = b; store.set('surrklank-led-board', b); current = firstOpen(); render(); }} }};
document.addEventListener('keydown', (e) => {{ if (e.key === 'ArrowRight') $('next').click(); if (e.key === 'ArrowLeft') go(current - 1); }});
render();
</script></body></html>
"""


def main() -> None:
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "assembly" / "surrklank-led-boards-steps.html"
    boards = {}
    for key, b in (("hdd", board_hdd()), ("lsm", board_lsm())):
        b.check()
        holes = [f"{c}{r}" for c in range(1, COLS + 1) for r in ROW_NAMES]
        boards[key] = {
            "name": b.title.split(": ")[-1],
            "base": {"top": base_svg(b, False), "bottom": base_svg(b, True)},
            "xy": {v: {show(h): [round(c, 1) for c in xy(h, v == "bottom")] for h in holes} for v in ("top", "bottom")},
            "steps": board_steps(b) + final_steps(key),
        }
    out.write_text(page(boards), encoding="utf-8")
    print(out, {k: len(v["steps"]) for k, v in boards.items()})


if __name__ == "__main__":
    main()
