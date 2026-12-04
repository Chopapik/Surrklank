# NOW: physical bring-up of PCB v0.1 (mainboard, panel, FDD module)
Goal: FDD module passes `BUS TEST ON` (D1–D3 blink, J11 pin 5 follows), then drives connected.
Done:
- Panel: MCP23017 U1 did not ACK (bad joint); reflowed, panel answers. OLED rotated 180° (commit 1b59c96).
- ATX switching from panel POWER works (user observed).
- FDD module: power OK (J5 5.09 V, U6 out 3.31 V). D5 was reversed; fixed.
- Mainboard FDD DATA path (G23 → RN5 pad 1/8 → J2 pin 1) blinks after rework.
- Module: J1 pin 1, U1 pin 2 and pin 18, J11 pin 2 (B_DATA) blink.
In progress: FDD module 1 passes BUS TEST: J11 pin 5 toggles 0 ↔ 3.3 V about every 1 s (user, multimeter).
  Earlier "frozen chain" and "CLK low only 1.9 V" readings were most likely taken while the test was not running
  (it stops on every ATX OFF) or with the multimeter averaging a changing signal. A second module with only
  U1, RN1, RN2, C1, C6, C7, U6 also passes DATA through U1 (pin 18 toggles).
Next step: fix D1–D4 orientation on module 1 (probably reversed like D5); then the 165 chain (D4, TRACK0/WP),
  then a first drive. Commit docs/FIRMWARE.md bus-test note when the user agrees.
Dead ends:
- Readings right after ATX off/on or rework can be stale: bus test stops on ATX OFF; restart ESP and re-enable before measuring.
- D1–D4 on the FDD module are probably reversed like D5; judge by pin voltages, not LEDs.
- `i2c_master_probe` timeouts do not mean SCL held low (see docs/FIRMWARE.md).
Waiting for user: decide next step (LEDs, 165 chain, first drive) and whether to commit.
Unverified: 595 parallel outputs to the drives; 165 chain (D4); actuator module not started.
Read first: docs/WIRING.md (FDD module circuit), docs/FIRMWARE.md (Bring-up chain test), hardware/tools/module_common.py (J11, U1 pins).
Probe guides (not in repo, regenerate if lost): /private/tmp/claude-501/s/333386492455/scratchpad/guide/
