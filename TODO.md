# Backlog

Tasks for later, one or two lines each. The task in progress lives in
`.claude/NOW.md`.

## Music player

- [ ] (2026-12-20) Music player in progress on `feature/music-player`: decisions in
  `docs/decisions/music-player.md`, current step in `.claude/NOW.md`.

## Instrument characterization (planned for January 2027)

Needed for allocation variants (b) and (c) of the Music player and for thesis P1. Nothing
has been recorded on the PCB platform; the last recordings (November) used the hand-wired
set. Recording protocol: electromechanical-midi-thesis `docs/07_AKUSTYKA_I_CZAS.md`.

- [ ] (2026-12-20) Update the FDD inventory (thesis `docs/13_INWENTARZ_FDD.md`, models of the
  8 November drives) to PCB slots FDD 1-12 before any recording, because slot numbers now
  follow the module chain, not the old wiring.
- [ ] (2026-12-20) Record every FDD, LSM and HDD alone on a note ladder; by ear some FDDs are
  louder and less dynamic than others (observation, not measured).
- [ ] (2026-12-20) HDD sync: film hits and the HDD LEDs in slow motion to see whether the LED
  (the firmware command) and the audible hit line up per drive, and how rubber type and
  length change the lag.

## LSM sound

- [ ] (2026-12-18) Gritty ("sand") LSM tone, clearest at 300 Hz: the same irregular pattern on
  every run, every motor, alone or together. Two-coil drive did not help (branch
  `experiment/lsm-two-coil`). Next: start LSM 1, then LSM 2 about 1 s later (per-motor Start
  buttons) and press the shaft lightly; if the grit follows each motor's own start, add a startup
  ramp (as FDD `de57bcd`), otherwise an LSM step-timing log like `FDD_CADENCE`.

## Hardware faults and tests

- [ ] (2026-12-19) LSM4 (module 3 M4) rare fault after a long time awake, about 1 per 15-30 s in
  the sweep, also with no motor. Suspect M4 joints: reflow DRV pins 6/9/10, RN11 pins 4/5, U5 pin
  14, then rerun the service-mode sweep. A scope on M4 nFAULT would settle wake glitch vs OCP.
- [ ] (2026-12-20) HDD free arm: take the rubber off HDD 4, set its arm to the middle by hand,
  `HDD ARM 4 FREE`, then play a note ladder at a few tone pushes; listen for knocks at low notes
  and watch whether the arm creeps over a long tone. Not run on hardware yet.
- [ ] (2026-12-19) HDD: one rubber type for all drives, then push-to-thud lag per drive, then a
  per-drive lead in the beat. Still to test: `HDD DIR`, BRAKE vs COAST landing, lowest clean
  note, coil resistance and heat; HDD 5-8 (module 2) by ear after the ULT fix.
- [ ] (2026-12-19) Still unverified: LSM pitch and coil heating, BLE disconnect ending service
  mode, whether ULT can fault while EEP holds a driver asleep; FDD module 3 is not built.

## Stepper ideas from electromechanical-midi

Source: `firmware/controller/include/orchestra_core.h` (`FloppyDrive`, `Sled`)
in electromechanical-midi at `cb9ea45`. Rewrite in Surrklank conventions, never
copy; revalidate on hardware. Only the old FDD worked on hardware; DVD was a
user report, not a measurement.

- [ ] (2026-12-18) FDD next note without re-homing: a retune action accepted only
  in `playing` (new rate, keep leg/position/direction, next due = min(due,
  now + new period)); let a finished drive known at TRACK0 stay ready so the next
  commit skips homing, because each note would otherwise wait for homing.
- [ ] (2026-12-18) FDD top note: measure each drive at 300/350/400 Hz with
  `FDD_CADENCE` and a tuner; raise the 300 Hz software bound only to what passes
  (old 410 Hz was measured on different drives).
- [ ] (2026-12-18) FDD per-drive settings in NVS (`drive_settings`): outward
  travel, direction guard, max rate; current global values become defaults.
- [ ] (2026-12-18) FDD event trace: ring buffer of the last ~16 events (SELECT,
  DIR, TRACK0, STEP, STOP, µs timestamps) for one drive, printed over UART on
  demand, for faults like FDD 6.
- [ ] (2026-12-18) LSM acceleration ramp and braking, only if a carriage or load
  returns: derive each step period from the ramp while keeping exact `due` times
  (not the old tick-based accumulator, which adds pitch jitter).

## Firmware

- [ ] (2026-12-19) `FDD SELECT` checks only FDD activity before its NVS write, while `LSM DRIVE`
  and `HDD DIR` check every instrument; an LSM tone could stall during the flash write. Use the
  same "nothing moves" check in `instruments::set_fdd_select` (reply `ERR FDD BUSY`).
