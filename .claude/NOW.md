# NOW: design the Music player (MIDI -> plan -> ESP32 playback)
Goal: MIDI file plays on FDD/LSM/HDD; backend arranges with provenance per
note, ESP32 plays the plan on its own clock and reports progress.
Done: every design decision agreed and logged in docs/decisions/music-player.md
(branch feature/music-player, step 1 committed). Step 1 built: backend
Features/Player (MIDI reader with DryWetMIDI, ArrangerA (variant A, version 1, shown "A v1"), plan with
provenance, PlayerService/Controller), xUnit tests in tests/Surrklank.Tests
(19 pass), frontend features/player (track table, manual mapping, summary).
In progress: nothing half-made.
Next step: step 2, firmware sequencer (instruments layer) + FDD song calls
(home once, retune without homing, SELECT only during notes, kept in pause)
with offline tests in firmware/tests/.
Dead ends: HDD grid upload over FFF1 text (about 3.5 s for 64 steps x 4
drives); DryWetMIDI's writer splits meta events into their own chunk, so test
files are built type 1 with a tempo chunk or written SingleTrack.
Waiting for user: understanding checks marked open in the log.
Unverified: player UI not opened in a browser (only vitest); no firmware yet.
Read first: docs/decisions/music-player.md, TODO.md (Music player),
docs/FIRMWARE.md#firmware-layers, firmware/include/instruments.h,
../electromechanical-midi-thesis/docs/04_PLAN_BADAN.md (section "Ścieżka na urządzenie").
