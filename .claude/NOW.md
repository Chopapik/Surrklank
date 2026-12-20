# NOW: design the Music player (MIDI -> plan -> ESP32 playback)
Goal: MIDI file plays on FDD/LSM/HDD; backend arranges with provenance per
note, ESP32 plays the plan on its own clock and reports progress.
Done: design agreed (docs/decisions/music-player.md). Step 1 (efe3eca):
MIDI reader + ArrangerA + track table. Step 2 (0243c0f): firmware
song_sequencer and FDD song mode. Step 3 (this commit): FFF3 upload
(firmware song_plan.cpp + player_mode.cpp, PLR commands; backend
PlanEncoder, LoadSongUseCase, PlayerDeviceService) and UI controls
(Wyślij do ESP32, Graj/Wznów, Pauza, Od początku, Stop, position).
In progress: nothing half-made.
Next step: user flashes the firmware over USB (OTA is removed; the first
flash also writes the new single-app partition table) and, only with the user's word,
a bench test: send flcl.mid, play, pause, stop; then step 4 (panel
PLAY/PREV/STOP while a song is loaded, per-note FFF2 reports).
Dead ends: HDD grid upload over FFF1 text (about 3.5 s for 64 steps x 4
drives); DryWetMIDI's writer splits meta events into their own chunk, so test
files are built type 1 with a tempo chunk or written SingleTrack.
Waiting for user: understanding checks marked open in the log.
Unverified: nothing of the player ran on hardware: FFF3 throughput and lost
writes on macOS, songs now stored in the 1 MiB `song` flash partition
(needs a USB flash for the new partition table; sector erase
stalls during upload and mmap on the device are untested), 2 ms select lead, ramp after rests, CPU
load. backend/checks/test_laboratory_timing.py fails before this work (its
fake LaboratoryState lacks DeviceCount).
Read first: docs/decisions/music-player.md, docs/BLE-PROTOCOL.md#fff3-song-plan-upload,
docs/FIRMWARE.md#music-player-sequencer, firmware/src/player_mode.cpp,
backend/Features/Player/PlayerDeviceService.cs.
