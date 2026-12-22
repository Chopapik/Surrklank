# NOW: design the Music player (MIDI -> plan -> ESP32 playback)
Goal: MIDI file plays on FDD/LSM/HDD; backend arranges with provenance per
note, ESP32 plays the plan on its own clock and reports progress.
Done: steps 1-3 (docs/decisions/music-player.md), merged to main: MIDI reader,
arranger A v3 (chords split per part), firmware song_sequencer, FFF3 upload
(song_plan.cpp + player_mode.cpp, PLR commands), UI controls, mapping saved
per MIDI file with JSON export/import, per-note device table, browser
preview, seek bar and note map. HDD plays drums only; BLE OTA is removed.
In progress: nothing half-made.
Next step: step 4 (panel PLAY/PREV/STOP while a song is loaded, per-note
FFF2 reports). Flashing (USB; the first flash also writes the new partition
table) and bench tests only with the user's word.
Dead ends: HDD grid upload over FFF1 text (about 3.5 s for 64 steps x 4
drives); DryWetMIDI's writer splits meta events into their own chunk, so test
files are built type 1 with a tempo chunk or written SingleTrack.
Waiting for user: understanding checks marked open in the log.
Unverified: commit d7746f8 records the user's bench listening (Bad Apple,
FLCL, Police, Radiohead) but no measurements; ask what was run. No record
of a hardware check for: FFF3 throughput and lost
writes on macOS, songs now stored in the 1 MiB `song` flash partition
(needs a USB flash for the new partition table; sector erase
stalls during upload and mmap on the device are untested), 2 ms select lead, ramp after rests, CPU
load. backend/checks/test_laboratory_timing.py fails before this work (its
fake LaboratoryState lacks DeviceCount).
Read first: docs/decisions/music-player.md, docs/BLE-PROTOCOL.md#fff3-song-plan-upload,
docs/FIRMWARE.md#music-player-sequencer, firmware/src/player_mode.cpp,
backend/Features/Player/PlayerDeviceService.cs.
