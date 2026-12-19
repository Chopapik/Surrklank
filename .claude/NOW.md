# NOW: three-layer firmware done on a branch; check by ear, merge, then the Music player
Goal: Laboratory sits on shared Instruments + Platform layers (done in code), verified on
  the device, merged to main; then design the Music player on `instruments::` calls.
Done (branch `refactor/three-layer-firmware`, not merged):
- `fdd_control.cpp` split into `motion_bus` (platform), `instruments` (engines, start
  gate, owner idle/laboratory/player/service, ATX lock) and `laboratory_mode` /
  `service_mode` (FFF1 parsers). Replies byte-identical. Commit 52dd003.
- ATX instruments lock now held by LSM and HDD too (ATX OFF and OTA wait). Commit da4f942.
- Layers, rules and reasons: docs/FIRMWARE.md#firmware-layers. Build and all
  firmware/tests pass offline.
In progress: nothing half-made in code.
Next step: with the user's upload authorization, flash the branch (ATX OFF during upload),
  then by ear: LAB FDD batch, LSM PLAY, HDD PLAY/HIT/BEAT, SVC ON/OFF, panel STOP, and that
  ATX OFF is refused while an LSM tone plays. Then merge without squashing.
After that: Music player design (song upload once, ESP32 plays and reports): decide how the
  player schedules notes (HDD beat may become a song on that scheduler) and how it prepares FDD.
Also open:
- LSM4 (module 3 M4) rare fault after a long time awake, about 1 per 15-30 s in the sweep,
  also with no motor. Suspect M4 joints: reflow DRV pins 6/9/10, RN11 pins 4/5, U5 pin 14,
  then rerun the service-mode sweep. Scope on M4 nFAULT would settle wake glitch vs OCP.
- HDD: one rubber type for all drives, then push-to-thud lag per drive, then per-drive lead
  in the beat. Still to test: `HDD DIR`, BRAKE vs COAST landing, lowest clean note, coil
  resistance and heat. HDD 5-8 (module 2) not tested by ear after the ULT fix.
- Backlog: [TODO.md](../TODO.md) (FDD SELECT activity check, LSM grit).
Dead ends:
- Longer direction guard (15 ms) and an 8-pulse release limit did not fix FDD 6.
- Steps at the requested rate sounded an octave low on LSM: now two steps per period.
Waiting for user: upload authorization for the by-ear check.
Unverified: the whole refactor on hardware; LSM pitch and coil heating; BLE disconnect ending
  service mode; FDD module 3 not built; whether ULT can fault while EEP holds a driver asleep.
Read first: docs/FIRMWARE.md (Firmware layers, LSM/HDD Laboratory), firmware/include/instruments.h,
  firmware/include/motion_bus.h.
