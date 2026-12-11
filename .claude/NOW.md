# NOW: 3-module actuator chain bring-up (ULT read fault blocks LSM on module 3)
Goal: LSM 1-4 play on actuator module 3; then delete this file.
Done (committed on `pcb-modules`: "hardware: add hand-assembly guides…" and
  "firmware, app: service mode, LSM Laboratory and the three-module actuator chain"):
- Bring-up (2026-12-06): mainboard, panel, two FDD modules, actuator module 1 work
  (docs/FIRMWARE.md "Bring-up chain test").
- Service mode (service_bench.cpp, Features/Service, features/service) and LSM Laboratory
  (lsm_engine.cpp, Features/Lsm, features/lsm): wave drive, one direction, no homing,
  two steps per heard period.
- Actuator chain map (2026-12-11), firmware/include/actuator_map.h +
  docs/WIRING.md#actuator-chain-map: modules 1-2 M1-M2 `spare` (DRV8833, no role, service mode
  only, never Laboratory), M3-M4 `reserved` (no DRV8833); module 3 M1-M4 = LSM 1-4. HDD LEDs
  follow no bridge, only the LED test / SVC LEDSET; LSM LEDs follow module 3.
- That image is on the device: USB upload 2026-12-11 with ATX OFF, identity 49e7ac0a…,
  verified by the app job (identity + PONG).
- LED boards: HDD board works (2026-12-08); LED running test passes through all 3 modules
  (user observation 2026-12-11).
In progress: ULT (nFAULT) read of the actuator chain is wrong. Raw fault mask 0xFF0 (modules
  2 and 3 all LOW), later 0xF00 (module 3 all LOW). An open input reads HIGH (pull-up), so
  suspect CLK165 (pin 11) missing or /PL (pin 9) stuck LOW from module 2 on. Not measured.
  Effect: every LSM PLAY gets ERR LSM FAULT; service mode re-sleeps module 3 slots at once.
Next step: with ATX ON, measure /PL (IDC pin 9, idle ~3.3 V) and CLK165 (pin 11) at module 2
  and 3 IN; with ATX OFF, continuity of pins 9/11 module 1 OUT -> module 2 IN -> its 244/165
  and on to module 3. Then SVC INFO `faults` must read 0 and LSM 1 on module 3 must play.
  Claude may switch ATX on/off for these tests.
Also open: LSM LED board had a 3.3 V-GND short (suspects O16-O17, I13-J13, J12-J13, I14-J14,
  595 orientation, C1); confirm with the user whether it is fixed.
Dead ends:
- A longer direction guard (15 ms) and an 8-pulse release limit did not fix FDD 6: reverted.
- Steps at the requested rate sounded an octave low on LSM: now two steps per period.
Waiting for user: delete the untracked docs/decisions/service-mode.md (its decisions are in
  the body of the "firmware, app: service mode…" commit; Claude's delete was blocked by the permission check).
Unverified: LSM on module 3 (blocked by ULT); LSM pitch after the two-step change, coil
  heating; BLE disconnect ending service mode; FDD module 3 not built.
Read first: docs/WIRING.md (Actuator chain map, Running-LED boards), docs/FIRMWARE.md
  (Bring-up chain test, Service mode, LSM Laboratory), firmware/include/actuator_map.h.
