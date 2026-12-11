#!/usr/bin/env python3
"""Write the clickable net map for checking the LED perfboards with a multimeter.

Same board data as led_boards_guide.py. Clicking a hole (or a net button) dims
the board and marks every point of that net with a number; the clicked hole
becomes the fixed probe S. The page lists the points that must beep against S,
then one hole of every neighbouring net that must stay silent (a beep there is
a solder bridge), and predicts the reading between any two typed holes. One
net at a time, numbers on the drawing match the list, and ticks are stored in
the browser, because the check must not depend on remembering what was done.

Usage: python3 hardware/tools/led_boards_nets.py [output.html]
"""
from __future__ import annotations

import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from led_boards_guide import (  # noqa: E402
    BH, BW, COLS, CSS, NET_STYLE, PAD, ROW_NAMES, ROWS, Board, board_hdd, board_lsm, draw_parts, hole,
    net_colour, show,
)
from led_boards_steps import bare_frag, base_svg, jumper_frag, xy  # noqa: E402

MAIN_NETS = ["GND", "3V3", "+5V", "DATA", "CLK", "LATCH", "OE"]
REF_KIND = ["kf301", "idc", "to92", "dip16", "cap", "res", "led_v", "led_h"]


def net_label(net: str) -> str:
    if net in NET_STYLE:
        return NET_STYLE[net][1]
    if net.startswith("NC"):
        return "wolny pin"
    if m := re.fullmatch(r"LED(\d+)", net):
        return f"wyjście 595 → R{m[1]} (HDD) / anoda D{m[1]} (LSM)"
    if m := re.fullmatch(r"A(\d+)", net):
        return f"R{m[1]} → anoda D{m[1]}"
    if net == "DATA_U1":
        return "QH′ (U1 pin 9) → R9"
    if net.endswith("_OUT"):
        return f"{NET_STYLE[net[:-4]][1]} → J3 (taśma do LSM)"
    return net


def pin_label(p: dict, h: str) -> str:
    k, ref = p["kind"], p["ref"]
    c, r = hole(h)
    if k == "dip16":
        i = c - p["col"]
        return f"{ref} pin {i + 1 if ROW_NAMES[r] == p['bottom'] else 16 - i}"
    if k == "idc":
        return f"{ref} pin {p['num'][h]}"
    if k == "kf301":
        return f"{ref} zacisk {'+5 V' if p['pins'][h] == '+5V' else 'GND'}"
    if k == "to92":
        return f"{ref} MCP1700 {('GND', 'VIN', 'VOUT')[list(p['pins']).index(h)]}"
    if k.startswith("led"):
        return f"{ref} ({p['label']}) {'anoda' if list(p['pins']).index(h) == 0 else 'katoda'}"
    return f"{ref} {p['value'].split(',')[0].split(' (')[0]}"


def all_nets(b: Board) -> dict[str, str]:
    nets = dict(b.pins)
    for net, path in b.bare:
        for h in path:
            nets[h] = net
    return nets


def relations(b: Board) -> dict[str, list[str]]:
    """What sits directly between two nets, and what a meter shows across it."""
    rel: dict[str, list[str]] = {}
    for p in b.parts:
        k, nets = p["kind"], list(p["pins"].values())
        if k == "res":
            value = p["value"].split(",")[0]
            text = f"przez {p['ref']} ({value}): omomierz ok. {value}"
        elif k == "cap":
            text = f"przez kondensator {p['ref']}: najwyżej krótkie piknięcie na starcie"
        elif k.startswith("led"):
            text = f"przez diodę {p['ref']}: może lekko błysnąć"
        elif k == "to92":
            text = f"przez stabilizator {p['ref']}"
        else:
            continue
        for i, a in enumerate(nets):
            for c in nets[i + 1:]:
                if a != c:
                    rel.setdefault("|".join(sorted((a, c))), []).append(text)
    return rel


def highlight(b: Board, net: str, bottom: bool) -> str:
    o = []
    for n, path in b.bare:
        if n == net:
            pts = " ".join("%.1f,%.1f" % xy(h, bottom) for h in path)
            o.append(f'<polyline points="{pts}" class="hi-under"/><polyline points="{pts}" class="hi"/>')
    for n, a, c in b.insulated:
        if n == net:
            (x1, y1), (x2, y2) = xy(a, bottom), xy(c, bottom)
            sign = 1 if bottom else -1  # the top view sees the same arc from the other side
            qx = (x1 + x2) / 2 - (y2 - y1) * 0.12 * sign
            qy = (y1 + y2) / 2 + (x2 - x1) * 0.12 * sign
            d = f"M{x1:.1f},{y1:.1f} Q{qx:.1f},{qy:.1f} {x2:.1f},{y2:.1f}"
            o.append(f'<path d="{d}" class="hi-under"/><path d="{d}" class="hi{"" if bottom else " under"}"/>')
    return "".join(o)


def board_data(b: Board) -> dict:
    nets = all_nets(b)
    part_of = {h: p for p in b.parts for h in p["pins"]}
    out: dict[str, dict] = {}
    for net in dict.fromkeys(nets.values()):
        holes = [h for h, n in nets.items() if n == net]
        pins = [h for h in holes if h in b.pins]
        ref = min(pins, key=lambda h: (REF_KIND.index(part_of[h]["kind"]), hole(h)))
        points = [ref] + sorted((h for h in pins if h != ref), key=hole)
        quiet: dict[str, dict] = {}
        for h in holes:
            c, r = hole(h)
            for dc, dr in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                if not (1 <= c + dc <= COLS and 0 <= r + dr < ROWS):
                    continue
                n = f"{c + dc}{ROW_NAMES[r + dr]}"
                if n in nets and nets[n] != net:
                    q = quiet.setdefault(nets[n], {"net": nets[n], "h": show(n), "pairs": []})
                    q["pairs"].append([show(h), show(n)])
        out[net] = {
            "label": net_label(net) if not net.startswith("NC") else f"wolny pin ({pin_label(part_of[holes[0]], holes[0])})",
            "colour": net_colour(net),
            "ref": show(ref),
            "points": [{"h": show(h), "what": pin_label(part_of[h], h)} for h in points],
            "wire": [show(h) for h in holes if h not in b.pins],
            "quiet": sorted(quiet.values(), key=lambda q: hole(next(k for k in nets if show(k) == q["h"]))),
            "frag": {"top": highlight(b, net, False), "bottom": highlight(b, net, True)},
        }
    every = [f"{c}{r}" for c in range(1, COLS + 1) for r in ROW_NAMES]
    wires = "".join(bare_frag(n, p) for n, p in b.bare) + "".join(jumper_frag(n, a, c) for n, a, c in b.insulated)
    return {
        "name": b.title.split(": ")[-1],
        "base": {"top": base_svg(b, False).replace("{overlay}", "".join(draw_parts(b, lambda h: xy(h, False))) + "{overlay}"),
                 "bottom": base_svg(b, True).replace("{overlay}", wires + "{overlay}")},
        "xy": {v: {show(h): [round(c, 1) for c in xy(h, v == "bottom")] for h in every} for v in ("top", "bottom")},
        "holes": {show(h): n for h, n in nets.items()},
        "nets": out,
        "main": [n for n in MAIN_NETS if n in out],
        "rel": relations(b),
        "pcb": [PAD, PAD, round(BW, 1), round(BH, 1)],
    }


STYLE = CSS + """
body{font-size:18px}main{max-width:1240px}
.row{display:flex;flex-wrap:wrap;gap:8px;align-items:center;margin:8px 0}
button{font:inherit;padding:8px 14px;border:2px solid var(--ink);background:var(--bg);color:var(--ink);border-radius:6px;cursor:pointer}
button[aria-pressed=true]{background:var(--ink);color:var(--bg)}
.netbtn{font-weight:700}.netbtn .sw{width:14px;height:14px}
.layout{display:grid;grid-template-columns:minmax(0,1.7fr) minmax(320px,1fr);gap:18px;margin-top:6px}
@media(max-width:900px){.layout{grid-template-columns:1fr}}
#view svg{cursor:crosshair}#hover{font-family:ui-monospace,Menlo,monospace;color:var(--mute);min-height:1.6em}
.panel h2{border:0;margin:0 0 4px;padding:0;font-size:28px}.big{font-size:20px}
.box{background:var(--panel);padding:10px 14px;border-radius:6px;margin:0 0 10px}
.box h3{margin:0 0 6px;font-size:15px;text-transform:uppercase;letter-spacing:.05em}
ol.pts{list-style:none;padding:0;margin:0}ol.pts li{margin:3px 0}
ol.pts button{width:100%;text-align:left;border-width:1px;padding:6px 10px;display:flex;gap:10px;align-items:baseline}
ol.pts .n{display:inline-block;min-width:2.2em;text-align:center;font-weight:800;border-radius:4px;padding:0 4px}
.beep .n{background:#ffe600;color:#000}.quiet .n{background:#ff2d55;color:#fff}
ol.pts button.ok{opacity:.5}ol.pts button.ok .n{background:#9e9e9e;color:#000}
.h{font-family:ui-monospace,Menlo,monospace;font-weight:700}.via{display:block;font-size:14px;color:var(--mute)}
.scrim{fill:#000;opacity:.62}
.hi-under{fill:none;stroke:#000;stroke-width:11;stroke-linecap:round;stroke-linejoin:round}
.hi{fill:none;stroke:#ffe600;stroke-width:6;stroke-linecap:round;stroke-linejoin:round}.hi.under{stroke-dasharray:8 6}
.m-beep{fill:#ffe600;stroke:#000;stroke-width:2.5}.m-done{fill:#9e9e9e;stroke:#000;stroke-width:2}
.m-quiet{fill:#ff2d55;stroke:#fff;stroke-width:2.5}.m-qring{fill:none;stroke:#ff2d55;stroke-width:3;stroke-dasharray:4 3}
.m-probe{fill:#fff;stroke:#000;stroke-width:4}.m-b{fill:#00e5ff;stroke:#000;stroke-width:3}.m-wire{fill:#ffe600;stroke:#000;stroke-width:1.5}
.m-empty{fill:none;stroke:#00e5ff;stroke-width:4}
.mt{font:800 12px ui-monospace,Menlo,monospace;text-anchor:middle;fill:#000;pointer-events:none}.m-quiet+.mt{fill:#fff}
.result{font-size:20px;font-weight:700}input.hole{font:inherit;width:5.5em;padding:6px 8px;border:2px solid var(--ink);
border-radius:6px;background:var(--bg);color:var(--ink);text-transform:uppercase}
.hint{color:var(--mute);font-size:15px}
"""

PAGE = """<!DOCTYPE html>
<html lang="pl"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Surrklank: płytki LED, mapa połączeń</title><style>__STYLE__</style></head>
<body><main>
<h1>Płytki LED: mapa połączeń do multimetru</h1>
<details><summary><b>Jak mierzyć (przeczytaj raz)</b></summary><ol>
<li>Bez zasilania: ATX wyłączony, taśmy odpięte. Multimetr w trybie ciągłości (piszczyk).</li>
<li>Kliknij pole albo przycisk sieci. Reszta płytki ciemnieje, sieć świeci na żółto.</li>
<li>Jedna sonda na <b>S</b> i tam zostaje. Druga po kolei na żółte numery: każdy ma piszczeć. Kliknij wiersz po pisku.</li>
<li>Zakładka „Cisza”: druga sonda na czerwone numery. Tam pisk to mostek cyny; czerwone przerywane kółka pokazują,
gdzie leży styk do obejrzenia.</li>
<li>Numer nie piszczy? Przerwa między S a tym punktem. Kliknij punkt w połowie drogi (nowe S) i zawężaj.</li>
<li>Wlutowany 595: diody ochronne układu potrafią udawać połączenie. Zamień sondy miejscami: mostek piszczy w obie
strony, dioda tylko w jedną.</li>
<li>Shift + klik ustawia drugi punkt (B): strona podaje, czego się spodziewać między S a B.</li>
</ol></details>
<div class="row" id="boards"></div>
<div class="row"><span>Widok:</span><span id="views"></span><span class="hint">od spodu = tu są luty i druty</span></div>
<div class="row" id="netbtns"></div>
<details><summary>Inne sieci</summary><div class="row" id="morenets"></div></details>
<div class="layout">
<div><div id="view"></div><div id="hover"></div></div>
<div class="panel" id="panel"></div>
</div>
<p class="hint">Wygenerowane przez <span class="mono">hardware/tools/led_boards_nets.py</span> z tych samych danych co
<a href="surrklank-led-boards.html">pełny poradnik</a> i <a href="surrklank-led-boards-steps.html">kroki</a>.</p>
</main>
<script>
const BOARDS = __DATA__;
// Ticks live in localStorage; a page without storage (data: preview) keeps them in memory.
const memory = {};
const store = {
  get: (k) => { try { return localStorage.getItem(k); } catch { return memory[k] ?? null; } },
  set: (k, v) => { try { localStorage.setItem(k, v); } catch { memory[k] = v; } },
};
let board = store.get('surrklank-led-nets-board') || 'hdd';
let view = 'bottom', tab = 'beep', sel = null, other = null;
const $ = (id) => document.getElementById(id);
const esc = (s) => String(s).replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
const B = () => BOARDS[board];
const tickKey = (net) => `surrklank-led-nets-${board}-${net}-${tab}`;
const ticks = (net) => JSON.parse(store.get(tickKey(net)) || '[]');
function tick(net, h) {
  const t = ticks(net), i = t.indexOf(h);
  if (i < 0) t.push(h); else t.splice(i, 1);
  store.set(tickKey(net), JSON.stringify(t));
  render();
}
function mark(h, cls, text, r) {
  const p = B().xy[view][h];
  if (!p) return '';
  return `<circle cx="${p[0]}" cy="${p[1]}" r="${r}" class="${cls}"/>` +
    (text ? `<text x="${p[0]}" y="${p[1] + 4.2}" class="mt">${text}</text>` : '');
}
function what(h) {
  const b = B(), net = b.holes[h];
  if (!net) return 'puste pole';
  const pt = b.nets[net].points.find((p) => p.h === h);
  return (pt ? pt.what : 'drut') + ' · ' + b.nets[net].label;
}
function expect(a, c) {
  const b = B(), na = b.holes[a], nc = b.holes[c];
  if (a === c) return 'To samo pole.';
  if (!na || !nc) return 'Cisza: puste pole nie jest z niczym połączone. Pisk = mostek albo zbędny drut.';
  if (na === nc) return 'Piszczy: ta sama sieć (' + b.nets[na].label + '). Cisza = przerwa w lucie albo drucie.';
  const via = b.rel[[na, nc].sort().join('|')];
  if (via) return 'Nie piszczy (' + via.join('; ') + '). Pisk = mostek.';
  return 'Cisza: różne sieci (' + b.nets[na].label + ' i ' + b.nets[nc].label + '). Pisk = mostek albo pomylony przewód.';
}
const plural = (n) => n === 1 ? 'punkt' : n % 10 >= 2 && n % 10 <= 4 && (n % 100 < 12 || n % 100 > 14) ? 'punkty' : 'punktów';
function select(h, net) {
  const b = B();
  net = net || b.holes[h];
  sel = net ? { net, probe: h || b.nets[net].ref } : { empty: h };
  other = null;
  tab = 'beep';
  render();
}
function points() {
  const N = B().nets[sel.net];
  return tab === 'beep'
    ? N.points.filter((p) => p.h !== sel.probe).map((p) => ({ h: p.h, text: p.what }))
    : N.quiet.map((q) => ({ h: q.h, text: B().nets[q.net].label + ' — styki: ' + q.pairs.map((p) => p.join('↔')).join(', '),
                            via: B().rel[[sel.net, q.net].sort().join('|')] }));
}
function render() {
  const b = B();
  let o = '';
  if (sel && sel.net) {
    const N = b.nets[sel.net], t = ticks(sel.net), [x, y, w, h] = b.pcb;
    o += `<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="5" class="scrim"/>` + N.frag[view];
    for (const hh of N.wire) o += mark(hh, 'm-wire', '', 5);
    if (tab === 'quiet') {
      for (const q of N.quiet) for (const [, n] of q.pairs) o += mark(n, 'm-qring', '', 12);
      for (const p of N.points) o += mark(p.h, 'm-wire', '', 6);
    }
    points().forEach((p, i) => { o += mark(p.h, t.includes(p.h) ? 'm-done' : tab === 'beep' ? 'm-beep' : 'm-quiet', t.includes(p.h) ? '✓' : i + 1, 11); });
    o += mark(sel.probe, 'm-probe', 'S', 13);
  } else if (sel) {
    o += mark(sel.empty, 'm-empty', '', 13);
  }
  if (other) o += mark(other, 'm-b', 'B', 12);
  $('view').innerHTML = b.base[view].replace('{overlay}', o);
  $('boards').innerHTML = Object.keys(BOARDS).map((k) => `<button aria-pressed="${k === board}" data-board="${k}">Płytka ${BOARDS[k].name}</button>`).join('');
  $('views').innerHTML = [['bottom', 'od spodu'], ['top', 'od góry']].map(([v, n]) => `<button aria-pressed="${v === view}" data-view="${v}">${n}</button>`).join(' ');
  const btn = (n) => `<button class="netbtn" aria-pressed="${!!sel && sel.net === n}" data-net="${n}"><span class="sw" style="background:${b.nets[n].colour}"></span>${esc(b.nets[n].label)}</button>`;
  $('netbtns').innerHTML = b.main.map(btn).join('') + '<button data-clear="1">Wyczyść (Esc)</button>';
  $('morenets').innerHTML = Object.keys(b.nets).filter((n) => !b.main.includes(n) && !n.startsWith('NC')).sort((x, y) => b.nets[x].label.localeCompare(b.nets[y].label, 'pl', { numeric: true })).map(btn).join('');
  $('panel').innerHTML = panel();
}
function panel() {
  const b = B();
  if (!sel) return '<h2>Kliknij pole na płytce</h2><p class="big">albo przycisk sieci powyżej, np. masa GND.</p>';
  if (sel.empty) return `<h2>${sel.empty}: puste pole</h2><p class="big">Nic nie powinno być tu przylutowane. Pisk do jakiegokolwiek punktu = mostek albo zbędny drut.</p>` + twoPoints(sel.empty);
  const N = b.nets[sel.net], t = ticks(sel.net), list = points();
  const done = list.filter((p) => t.includes(p.h)).length;
  const tabs = [['beep', '1 · Piszczy'], ['quiet', '2 · Cisza']].map(([k, n]) => {
    const c = k === tab ? `${done}/${list.length}` : '';
    return `<button aria-pressed="${k === tab}" data-tab="${k}">${n} ${c}</button>`;
  }).join(' ');
  const rows = list.map((p, i) => `<li><button class="${t.includes(p.h) ? 'ok' : ''}" data-tick="${p.h}"><span class="n">${t.includes(p.h) ? '✓' : i + 1}</span>
    <span><span class="h">${p.h}</span> ${esc(p.text)}${p.via ? `<span class="via">${esc(p.via.join('; '))}</span>` : ''}</span></button></li>`).join('');
  const probeWhat = what(sel.probe).split(' · ')[0];
  const how = tab === 'beep'
    ? 'Druga sonda po kolei na żółte numery. Każdy <b>musi piszczeć</b>. Kliknij wiersz po pisku.'
    : 'Druga sonda na czerwone numery. Ma być <b>cisza</b>. Pisk = mostek: obejrzyj czerwone przerywane kółka.';
  return `<h2><span class="sw" style="background:${N.colour};width:20px;height:20px"></span> ${esc(N.label)}</h2>
  <p class="big">${N.points.length} ${plural(N.points.length)} na tej płytce.</p>
  <div class="box"><h3>Sonda stała S</h3><span class="big"><span class="h">${sel.probe}</span> ${esc(probeWhat)}</span>
  <div class="hint">Klik na inne pole tej sieci przenosi S.</div></div>
  <div class="row">${tabs}</div>
  <div class="box"><p>${how}</p><ol class="pts ${tab}">${rows || '<li>Brak punktów do sprawdzenia.</li>'}</ol>
  ${t.length ? '<p><button data-reset="1">Odznacz wszystko w tej zakładce</button></p>' : ''}</div>
  ` + twoPoints(sel.probe);
}
function twoPoints(a) {
  return `<div class="box"><h3>Dwa punkty</h3><div class="row"><input class="hole" id="pa" value="${a}" aria-label="Punkt A">↔
  <input class="hole" id="pb" value="${other || ''}" placeholder="np. L13" aria-label="Punkt B"><button data-measure="1">Czego się spodziewać?</button></div>
  <div class="result" id="result">${other ? esc(expect(a, other)) : ''}</div><div class="hint">albo Shift + klik na płytce</div></div>`;
}
function holeAt(e) {
  const svg = $('view').querySelector('svg');
  const pt = svg.createSVGPoint();
  pt.x = e.clientX; pt.y = e.clientY;
  const p = pt.matrixTransform(svg.getScreenCTM().inverse());
  let best = null, dist = 13 * 13;
  for (const [h, [x, y]] of Object.entries(B().xy[view])) {
    const d = (x - p.x) ** 2 + (y - p.y) ** 2;
    if (d < dist) { dist = d; best = h; }
  }
  return best;
}
$('view').addEventListener('click', (e) => {
  const h = holeAt(e);
  if (!h) return;
  if (e.shiftKey && sel) { other = h; render(); return; }
  if (sel && sel.net && B().holes[h] === sel.net) { sel.probe = h; render(); return; }
  select(h);
});
$('view').addEventListener('mousemove', (e) => { const h = holeAt(e); $('hover').textContent = h ? h + ' · ' + what(h) : ''; });
document.addEventListener('click', (e) => {
  const d = e.target.closest('button')?.dataset;
  if (!d) return;
  if (d.board) { board = d.board; store.set('surrklank-led-nets-board', board); sel = other = null; }
  else if (d.view) view = d.view;
  else if (d.net) { select(null, d.net); return; }
  else if (d.clear) sel = other = null;
  else if (d.tab) tab = d.tab;
  else if (d.tick) { tick(sel.net, d.tick); return; }
  else if (d.reset) store.set(tickKey(sel.net), '[]');
  else if (d.measure) {
    const a = $('pa').value.trim().toUpperCase(), c = $('pb').value.trim().toUpperCase();
    if (!(a in B().xy.top) || !(c in B().xy.top)) { $('result').textContent = 'Wpisz pola jak na płytce: litera A–X i numer 1–18, np. L13.'; return; }
    if (a !== (sel ? sel.probe || sel.empty : null)) select(a);
    other = c;
  } else return;
  render();
});
document.addEventListener('keydown', (e) => {
  if (e.key === 'Escape') { sel = other = null; render(); }
  if (e.key === 'Enter' && e.target.classList?.contains('hole')) document.querySelector('[data-measure]').click();
});
render();
</script></body></html>
"""


def main() -> None:
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "assembly" / "surrklank-led-boards-nets.html"
    boards = {}
    for key, b in (("hdd", board_hdd()), ("lsm", board_lsm())):
        b.check()
        boards[key] = board_data(b)
    out.write_text(PAGE.replace("__STYLE__", STYLE).replace("__DATA__", json.dumps(boards, ensure_ascii=False)), encoding="utf-8")
    print(out, {k: len(v["nets"]) for k, v in boards.items()})


if __name__ == "__main__":
    main()
