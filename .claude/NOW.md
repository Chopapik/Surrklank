# NOW: first MIDI file on the actuators, then HDD tuning and the LSM4 fault
Goal: a MIDI file plays on LSM and HDD; HDD drives tuned; LSM4 long-awake fault fixed.
Done:
- LSM Laboratory (LSM 1-4, module 3) and HDD Laboratory (HDD 1-4, module 1) play on
  hardware without faults (user by ear, 2026-12-18), image `ee00bf03…` over USB.
- ULT wake fault fixed: 5 ms blanking after wake + first coil 1 ms after nSLEEP
  (docs/FIRMWARE.md, ULT paragraph in "Bring-up chain test"; actuator_map.h).
In progress: nothing half-made in code.
Direction (user decision 2026-12-18), three layers:
- Modes, each with its own protocol: Laboratory (one command = one action: tone, hit, simple
  16-step HDD rhythm), Music player (song uploaded once, ESP32 plays and reports), Service mode.
- Instruments, shared by the modes: FDD/LSM/HDD tone, HDD hit, stop, safety limits
  (fdd_engine, lsm_engine, hdd_engine).
- Platform, shared: bus and motion task, ATX/PWR_OK, ULT faults, LEDs, BLE, OTA.
  fdd_control.cpp mixes platform and all mode parsers: rename and split it along these layers later.
- Advanced HDD sequencer lives on branch `experimental/hdd-sequencer` (7fd9054), not on main; it may
  become part of the Music player. The ESP32 now runs `experiment/lsm-two-coil` (8dae2cf,
  identity 93d38a07…), not HDD SEQ.
Next step: ask the user how the MIDI file should reach LSM/HDD (existing FDD MIDI path or a
  new one), then read docs/ARCHITECTURE.md before building anything.
Also open:
- LSM4 (module 3 M4) rare fault after a long time awake, about 1 per 15-30 s in the sweep,
  also with no motor. Suspect M4 joints: reflow DRV pins 6/9/10, RN11 pins 4/5, U5 pin 14,
  then rerun the service-mode sweep. Scope on M4 nFAULT would settle wake glitch vs OCP.
- HDD: one rubber type for all drives, then push-to-thud lag per drive (A54 slow-motion
  video, red LED = push), then per-drive lead in the beat. Still to test: `HDD DIR`, BRAKE vs
  COAST landing, lowest clean note, coil resistance and heat. HDD 5-8 (module 2) not tested
  by ear after the fix; beat presets still use HDD 1-4 only.
Dead ends:
- Longer direction guard (15 ms) and an 8-pulse release limit did not fix FDD 6.
- Steps at the requested rate sounded an octave low on LSM: now two steps per period.
Waiting for user: MIDI test plan.
Unverified: LSM pitch and coil heating; BLE disconnect ending service mode; FDD module 3
  not built; whether ULT can fault while EEP holds a driver asleep.
Read first: docs/FIRMWARE.md (LSM Laboratory, HDD Laboratory, Bring-up chain test),
  docs/WIRING.md (Actuator chain map), firmware/include/actuator_map.h.
