# Bench checks on the built boards (temporary)

**Delete this file once every check below has passed and its consequences are
resolved.** It is a working checklist, not project documentation: results that
change the design belong in `docs/WIRING.md` and `hardware/README.md`, then this
file goes. Record measurements (value, conditions, date) separately from
observations and hypotheses. The file keeps its pre-order name and numbering
because the generated assembly guides (`tools/export_assembly.py`) refer to
"PRE-ORDER-CHECKS.md, punkt 6, 7 and 10".

The pre-order checks are done: the 1:1 dry fit and the DRV8833 and FDD
measurements are recorded in [hardware/README.md](README.md) and
[docs/WIRING.md](../docs/WIRING.md); the parts and soldering decisions are
built into the v0.1 boards.

## Checks

| # | Check | How | Look for | Result |
| --- | --- | --- | --- | --- |
| 5 | Ribbons | Continuity of all 16 wires and no neighbour shorts on every cable; both sockets on the same face, red wire on pin 1 | Every wire pin n to pin n | |
| 6 | +5 V on the J5 poles | **Before** fitting DRV8833 modules: with the PSU wires screwed in (red to the +5V poles, black to GND), measure each +5V pole to GND | Exactly +5 V on every +5V pole. 12 V means a yellow wire is connected: unplug at once | |
| 7 | Module 3.3 V | 5 V via the J5 terminal only, no ESP | 3.3 V ±0.1 V; AMS1117 not hot | |
| 8 | 3.3 V ripple | Oscilloscope (borrowed), probe with a short ground spring | No oscillation. Datasheet is silent on ceramics: if it misbehaves hand-fit a 22 µF tantalum or polymer (EIA 3216-18) on the C7 pads | |
| 9 | Back-power | ESP on +5VSB, ATX off, module connected by ribbon only (no J5 supply): measure the module 3.3 V rail | Above about 1.5 V is a problem. Record the value. D5 on the rail starts to glow near 1.8 V (red), so a lit D5 with ATX off means a back-powered rail | |
| 10 | Motor current | Bench supply with current limit or ammeter in the +5V line, one motor at a time | Start and hold current against the DRV8833 limit and one KF301 pole (rating of the bought part) | |
| 11 | Long ribbon | Longest planned ribbons, every module connected, motors under load, long run | Wrong or missing steps. Only on errors: oscilloscope on CLK and LATCH at the far end of the longest hop, ringing near 1.65 V. J11 taps add unterminated branches on CLK and LATCH (routed length, measured on the layout: FDD about 42 and 36 mm, actuator module about 15 and 28 mm); look at these first | |

## Open decision

| # | Decision | Notes | Result |
| --- | --- | --- | --- |
| 16 | Mounting hole H2 on the mainboard | Moved to x 70 mm so it clears the KF301 ATX terminal J1 (x 37-58 mm, y 66-74 mm): confirm that three or four holes fit the enclosure plan | |
