# Backlog

Tasks for later, one or two lines each. The task in progress lives in
`.claude/NOW.md`.

## LSM sound

- [ ] (2026-12-18) Gritty ("sand") LSM tone, clearest at 300 Hz: the same irregular pattern on
  every run, every motor, alone or together. Two-coil drive did not help (branch
  `experiment/lsm-two-coil`). Next: start LSM 1, then LSM 2 about 1 s later (per-motor Start
  buttons) and press the shaft lightly; if the grit follows each motor's own start, add a startup
  ramp (as FDD `de57bcd`), otherwise an LSM step-timing log like `FDD_CADENCE`.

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
