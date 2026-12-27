# Music player decisions

Timing: mixed (firmware, BLE protocol and the song format upfront; backend and
UI details logged while building)
Status: agreed, steps 1-3 built, not on hardware

## Goal and scope

Play a MIDI file on the Surrklank instruments (FDD, LSM, HDD): the backend
turns MIDI into a performance plan, the ESP32 plays the plan with its own
clock and reports progress. The plan keeps the provenance of every source note
(played as written, shifted by octaves, or omitted with a reason), because the
thesis measures arranger loss (MIDI -> plan) separately from execution loss
(plan -> sound).

Thesis inputs (electromechanical-midi-thesis, `docs/01_SZKIELET_PRACY.md`,
`docs/04_PLAN_BADAN.md`, state of 10-11.11.2026, author proposals, not yet
approved by the supervisor):

- Whole MIDI track to one device or a group of identical devices; no mixing of
  notes between tracks (mixing is an extension).
- Inside a track: polyphony reduced to one note (skyline: melody takes the
  highest, bass the lowest), single notes may move by whole octaves (smallest
  shift wins), omission is the last resort and always has a reason.
- Original pitch preferred; melody and bass before chord fill.
- Three allocation variants to compare on the same input: (a) rigid mapping,
  (b) nominal ranges only, (c) measured profiles. Hungarian method vs greedy
  for the track-device cost matrix.
- A4 = 440 Hz, equal temperament, error in cents.
- Seminar 10.12: MIDI is a "nice extra", not required by the topic; the author
  still wants it.

Out of scope for the first version: automatic role detection, mixing notes
between tracks, the audio tester (lives in the thesis repo).

## Decisions

Round 1, agreed 2026-12-20.

### Arrangement runs in the backend
- Decision: the ASP.NET backend reads the MIDI file, assigns tracks to
  devices and builds the plan with provenance per source note. The ESP32 only
  plays timed events.
- Why: the thesis needs every arranger decision logged and testable offline;
  the ESP32 has no room or reason to do that.
- Rejected alternative: parsing MIDI on the ESP32.
- Understanding: open

### Whole plan uploaded once, then PLAY
- Decision: the backend sends the complete plan over BLE, the ESP32 keeps it
  in its `song` flash partition and plays it on its own clock.
- Why: playback timing does not depend on BLE delays; a dense MIDI file
  arranges to over 10000 notes x 16 bytes, more than the heap's largest free
  block, while 1 MiB of flash holds 65536 notes.
- Rejected alternative: streaming chunks during playback (a BLE stall would
  mean a missing note or silence, plus underrun handling).
- Understanding: open

### First allocation variant: (a) rigid mapping
- Decision: the first version maps each MIDI track to a device (or group) chosen by the
  user, with skyline reduction inside the track and octave shifts. Variants
  (b) nominal ranges and (c) measured profiles come later and become the P2
  comparison. The only FDD range in variant (a) is 50-200 steps/s (Hz),
  set by the user 2026-12-20; notes outside it move by whole octaves into it,
  otherwise they are omitted with a reason. The plan marks this range as
  "nominal, not measured". Other ranges in variant (a), also set by the user
  2026-12-20: LSM 50-300 Hz. LSM was first 50-500 Hz; the
  user lowered it to 300 Hz the same day, because the firmware LSM engine
  refuses rates above 300 Hz (CPU load) and would reject the whole plan.
- Why: no instrument has been characterized on the PCB platform yet (the last
  recordings are from November, on the hand-wired set), and (a) needs no
  profile; it is also the thesis baseline, so it is not wasted work.
- Rejected alternative: starting with (c), which would leave nothing playable
  until the January measurements.
- Understanding: open

### FDD homes once per song
- Decision: every FDD used by the song homes once at song start; afterwards a
  player-only instrument call changes the pitch of a playing drive without
  re-homing (backlog "FDD next note without re-homing").
- Why: homing before each note delays every note.
- Rejected alternative: keeping today's per-tone batch with homing.
- Understanding: checked 2026-12-20 (user: the next note continues moving the
  head from where the previous note ended; parking per note would be a badly
  synchronized mess)

Round 2, agreed 2026-12-20.

### Every instrument plays from the first version
- Decision: FDD, LSM and HDD all play from the first player version; since
  A v2 an HDD plays only drum hits (see Arranger A rules).
- Why: the three firmware layers keep the player on `instruments::` calls, so
  LSM drive changes (one or two coils, the gritty tone) stay inside
  `lsm_engine` and do not touch the player; HDD sounds good by ear in user
  tests (not measured).
- Rejected alternative: FDD only first.
- Understanding: open

### HDD ideas come from `experimental/hdd-sequencer`
- Decision: the branch stays unmerged (the Laboratory sends one simple command
  and must not receive backend-prepared sequences); the player may reuse its
  ideas, rewritten for the player: per-hit strength as tenths of the drive's
  push time, a per-drive lead that starts a hit earlier to cover the
  push-to-thud lag, all timing on the ESP32.
- Why: already designed and host-tested once; the grid format itself does not
  scale to a song (a 64-step, 4-drive upload took about 3.5 s).
- Understanding: open

### FDD SELECT only while a note sounds
- Decision: a drive's SELECT is asserted only while it plays a note and is
  released during rests, so the drive's front LED shows when it plays. The
  head stays where the last note left it. STOP and the song end select every
  used drive and park it at TRACK0 (sensor-confirmed, as today).
- Why: the drive LED becomes a visible playing indicator; without SELECT a
  drive ignores STEP, so parking needs it.
- Rejected alternative: SELECT held for the whole song.
- Understanding: open
- Note: whether a drive needs a settling time between SELECT and the first
  STEP is unmeasured; check on hardware.

### The plan is a note list
- Decision: each plan record is one note: start time, device, pitch, length
  (plus HDD strength). A device plays one note at a time; the backend checks
  that no device has two notes at once before upload.
- Why: the ESP32 knows when every note ends, so a lost record cannot leave a
  drive playing forever.
- Rejected alternative: separate note-on / note-off events.
- Understanding: open

### Upload over a new characteristic FFF3
- Decision: service `0xFFF0` gets characteristic `0xFFF3` for the plan upload
  only: binary chunks written without response, a checksum at the end. FFF1
  keeps the text commands (load, play, stop), FFF2 the progress reports.
  Existing UUIDs do not change.
- Why: FFF1 is write-then-read; the sequencer branch measured about 0.15 s
  per write, so a 3000-note song would take minutes.
- Rejected alternative: FFF1 text upload.
- Understanding: open
- Note: actual FFF3 throughput on macOS/SimpleBLE is unmeasured.

Round 3, agreed 2026-12-20.

### MIDI is read like a synthesizer reads it
- Decision: any standard MIDI file is accepted; tempo changes and timing are
  followed exactly as a synthesizer would. The only limit is the number of
  devices: tracks beyond what the devices can take are left out, with a reason.
- Understanding: accepted without check (user's own requirement)

### The arranger is a separate, swappable algorithm
- Decision: the allocation algorithm ("arranger", Polish "algorytm
  przydziału") is one replaceable piece in the backend: input is the parsed
  MIDI song, output is the plan (note list) that goes to the ESP32 over FFF3.
  Variants are named by the thesis letters: A rigid rules (no profiles),
  B nominal ranges, C measured profiles. Every plan records which arranger
  and version made it.
- Why: the thesis compares variants on the same MIDI files, so swapping the
  arranger must not touch parsing, upload or playback.
- Understanding: open

### One song in flash
- Decision: the ESP32 holds one song in its `song` flash partition and forgets
  it at reset. Panel NEXT
  stays unused in this version (PREV restarts, see "Play, pause, stop").
- Rejected alternative: several songs in flash.
- Understanding: accepted without check

### Every note is reported
- Decision: the ESP32 reports every note it starts on FFF2 (note index),
  together with state changes and faults.
- Why: the thesis compares plan and execution note by note.
- Note: BLE load of dense passages is unmeasured; several notes may share
  one notification.
- Understanding: open

Round 4, agreed 2026-12-20.

### Arranger A rules
- Decision: drums (channel 10) -> HDD 1-3 as hits (kick HDD 1, snare HDD 2,
  hi-hat and cymbals HDD 3, velocity -> hit strength, other drum sounds
  omitted with a reason); the vocal/lead track (General MIDI voice/choir
  programs or a track name such as vocal, voice, lead) -> LSM 1; every other track -> FDD 1-12, then LSM 2-4, one track per
  device, busiest track (most notes) first; chords inside a track keep the
  highest note (skyline); notes outside the range move by whole octaves into
  it, otherwise omitted with a reason; tracks without a free device are left
  out with a reason.
- Why: the user's rules of thumb, no device profiles.
- A v2 (2026-12-20): the vocal is no longer doubled on HDD 4 and a melodic
  track mapped to an HDD is refused, because HDDs play no tones: a free arm
  cannot be kept in the middle without a position sensor (user decision after
  bench tests).
- A v3 (2026-12-20): a track has one device list per part. Notes starting at
  the same moment form a chord, sorted by pitch: part 1 is the highest, part 2
  the next lower, and so on; every device of a part plays it (doubling, each
  device in its own range), and a part may be left without a device (its notes
  omitted as chord_reduced). One device belongs to one part of one track. Each
  part plays one note at a time and is cut only by its own next note. One
  device per track keeps the v2 skyline, so the automatic mapping is unchanged.
  Drum parts keep their positions too (kick, snare, cymbals), so leaving out
  the kick keeps the snare on its HDD; a drum hit doubled on several HDDs
  counts as played if any HDD plays it. Mapping files saved by A v1 or v2 list
  a tone track's devices flat, and then they all played the same notes, so
  they load as one doubled part. Why: at the bench (user listening, not measured) Bad
  Apple and FLCL sounded good, Police mixed and Radiohead "2 + 2 = 5" harsh
  in dense passages; an offline look at those MIDI files showed their rhythm
  guitars play real chords (not power chords, whose dropped notes are octave
  copies), so keeping only the top note loses harmony. v2 doubled the top
  note on every device of a track, which added nothing.
- Understanding: open

### Manual override
- Decision: the UI shows A's automatic mapping; the user may change any track
  before loading. The plan marks overridden tracks as "manual", so thesis
  results can tell rule decisions from hand decisions. Applying a change saves
  every track with notes as shown (all become manual), because a device freed by
  the change would otherwise go back to the busiest automatic track, so a broken
  drive could not be kept out. Picking a device of another track takes it from
  that track; a track left without devices is skipped.
- The page blocks the upload while the table has unapplied changes, because the
  backend sends the last applied plan and the user would hear a mapping other
  than the one shown; "Cofnij zmiany" returns to it without saving.
- "Przywróć automatyczne" and "Importuj JSON" ask first when a manual mapping
  would be lost, because the saved file cannot be restored. An import with no
  matching track is refused, because an empty mapping deletes the file.
- Per-note table (2026-12-20): every track row has one cell per part
  ("Nuta 1 (najwyższa)", "Nuta 2", ... up to the track's largest chord, at most
  8; drums "Stopa", "Werbel", "Talerze") instead of a "+" button, because the
  user wanted a fixed grid where each chord note visibly has its own device.
  A cell opens a checkbox list, so one note can be doubled on several devices
  (user request).
- Preview (2026-12-20): the page plays notes in the browser (Web Audio, square
  waves close to an FDD buzz, noise bursts for drums and HDD hits): one track
  as written, one part of it, the whole song as written, or the applied plan
  with its octave shifts. Why: the user decides by ear how many chord notes a
  song needs to stay recognizable, before using the hardware; a full MIDI
  editor was rejected as too much work. The preview is a synthesizer sketch,
  not a model of the devices. One seek bar ("Pozycja podglądu") serves every
  preview: dragging it jumps the playing preview, and without one playing it
  sets where the next preview starts. It is preview only for now; the ESP32
  song position may use the same bar later. Under the bar a note map (fixed
  height, so the table does not jump) shows when the notes of the last
  preview sound: one colored row per part of a track (one row for a part
  preview, one per track for the whole song), on the bar's time axis; a click
  on the map seeks there.
- Understanding: accepted without check

### Version naming
- Decision: Player 0.1, 0.2... for the whole feature (0.1 = all instruments
  and arranger A v1); the arranger is named by two separate fields, variant
  (thesis letter A, B, C) and version (rule version 1, 2, ...), shown as
  "A v1", "A v2", "B v1" (changed from "A1", "A2" by the user 2026-12-20, so
  results group by variant without parsing a name); a plan format number inside the FFF3 upload, so the
  firmware rejects a plan it does not understand.
- Understanding: accepted without check

### Play, pause, stop
- Decision: after the MIDI is loaded in the UI the song waits; the user
  starts it with PLAY in the UI or on the panel. PLAY during playback pauses,
  PLAY again resumes. STOP ends the song, parks the drives and resets the
  position to the start. PREV pressed once restarts the song from the start
  without a stop.
- Understanding: open

Round 5, agreed 2026-12-20.

### MIDI reading library
- Decision: DryWetMIDI (MIT) reads MIDI files in the backend.
- Why: handles both file types and tempo maps; no own parser to debug.
- Rejected alternative: an own MIDI parser.

### Pause keeps SELECT
- Decision: during a pause every note goes silent, SELECT stays asserted, the
  heads stay where they are, the instruments and ATX stay claimed; resume
  continues from the same moment without homing. SELECT is released only
  during rests inside the song and at stop.
- Understanding: open

### Tests and build order
- Decision: the agent writes the arranger tests this time. Build order:
  1 backend MIDI reading + A v1 + UI track table (no sound), 2 firmware
  sequencer + FDD retune with offline tests, 3 FFF3 upload + PLR commands,
  4 panel buttons, note reports, UI controls, 5 hardware test only on the
  user's word.

## Behavior

1. The user picks a MIDI file in the UI. The backend reads it, arranger A v1
   proposes a mapping, the UI shows every track with its device and what it
   would shift or omit. The user may override tracks.
2. Load: the backend builds the plan (note list, arranger id, format number,
   song name, provenance kept in the backend) and uploads it over FFF3; the
   ESP32 checks the checksum and the format and replies over FFF1.
3. PLAY (UI or panel): the player claims the instruments (owner `player`, ATX
   lock), homes every FDD the song uses once, then plays notes on its own
   clock. FDD SELECT is held only while a note sounds; the head continues
   from where the last note ended. Every started note is reported on FFF2.
4. PLAY again pauses (silent, SELECT kept, heads stay), PLAY resumes; PREV restarts from the start; STOP or the
   song end parks every used FDD at TRACK0 (sensor-confirmed) and frees the
   instruments.
5. Faults (TRACK0 not confirmed, bus power lost, ULT fault) stop the song and
   are reported at once; nothing is replayed automatically.

## Structure

Backend `backend/Features/Player/`:
- `PlayerController`: upload MIDI, mapping, load, play/pause/stop (thin).
- `PlayerService`: the feature entry point, song state.
- `Midi/MidiSongReader`: MIDI file -> song (tracks, notes in seconds, tempo).
- `Arrangers/IArranger`, `Arrangers/ArrangerA` (variant A, version inside
  the class): song + overrides -> plan; `Arrangers/NoteParts` numbers the
  parts of a track (chord rank, drum kit piece) for the arranger and the preview.
- `Plan/PerformancePlan` (+ provenance per source note), `Plan/PlanEncoder`
  (binary format for FFF3).
- `UseCases/LoadSongUseCase` (arrange + encode + FFF3 upload through
  `ReserveAsync`), step 3.
- Tests: `tests/Surrklank.Tests/` (xUnit, outside `backend/` because the web
  project would otherwise compile the test files).

Step 3 built 2026-12-20: firmware `song_plan.cpp` (FFF3 decoder, CRC-32,
records decoded while they arrive) and `player_mode.cpp` (`PLR` commands),
characteristic `0xFFF3` in `ble_connection.cpp`, `instruments::song_unload`;
backend `Plan/PlanEncoder.cs`, `UseCases/LoadSongUseCase.cs`,
`PlayerDeviceService` (upload, PLR commands, `PLR INFO` polling, `player` in
the WebSocket state). The UI controls (send, play/resume, pause, restart, stop,
position) moved here from step 4 at the user's request, so the player can be
tried as soon as the hardware test is authorized; the upload checks that the
ESP32 received every byte after each 4 KB. Step 4 keeps the panel buttons and
the per-note FFF2 reports. Not on hardware.

Step 2 built 2026-12-20: `firmware/src/song_sequencer.cpp` (+ header),
FDD engine song mode (`prepare_song`, `hold`, `note`, `rest`, phase
`holding`), HDD hit strength, `instruments::song_*` and the `tick_song` hook;
host tests `test_song_sequencer.py`, additions to `test_fdd.py`,
`test_hdd_engine.py`, `test_instruments.py`. Not on hardware.

Step 1 built 2026-12-20: `Midi/Song.cs`, `Midi/MidiSongReader.cs`,
`Plan/PerformancePlan.cs`, `Arrangers/IArranger.cs`, `Arrangers/ArrangerA.cs`,
`PlayerService`, `PlayerController`, `DTOs/PlayerDto.cs`; frontend
`features/player/`. Encoder and upload are not written.

Firmware:
- `player_mode.cpp` (modes layer): PLR commands on FFF1, FFF3 upload,
  panel PLAY/PREV/STOP while a song is loaded, FFF2 reports.
- `song_plan.cpp` (platform-independent): plan buffer, checksum, format check.
- `sequencer.cpp` (instruments layer, platform-independent): fires plan
  notes at their times from the motion task hook.
- `instruments` additions: song-level FDD calls (home once, note with retune
  and SELECT per note), HDD hit with strength.
- `ble_connection.cpp`: characteristic `0xFFF3`.

Frontend `frontend/src/features/player/`: file picker, track table with
mapping and override, load/play/pause/stop, progress and the note reports.

Docs: BLE-PROTOCOL (FFF3, PLR commands, FFF2 player reports), FIRMWARE
(player mode, sequencer), ARCHITECTURE (Player feature).

## Verification

Offline: arranger unit tests on small MIDI fixtures, firmware scheduler tests
in `firmware/tests/`. Physical: playback on the bench only with explicit
authorization.

## Open questions

None blocking. Understanding checks marked "open" above are still to do.
