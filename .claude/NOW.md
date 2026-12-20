# NOW: design the Music player (MIDI -> plan -> ESP32 playback)
Goal: MIDI file plays on FDD/LSM/HDD; backend arranges with provenance per
note, ESP32 plays the plan on its own clock and reports progress.
Done: design agreed (docs/decisions/music-player.md). Step 1 (commit efe3eca):
backend MIDI reader + ArrangerA (A v1) + UI track table, xUnit tests.
Step 2 (committed with this NOW.md): firmware song_sequencer (instruments
layer), FDD engine song mode (home once, retune, SELECT only during notes,
kept in pause), HDD hit strength, instruments::song_* + tick_song; host tests.
In progress: nothing half-made.
Next step: step 3, FFF3 binary upload characteristic + plan encoder in the
backend (PlanEncoder, LoadSongUseCase) + PLR commands on FFF1 in a new
firmware/src/player_mode.cpp (modes layer) calling instruments::song_*.
Dead ends: HDD grid upload over FFF1 text (about 3.5 s for 64 steps x 4
drives); DryWetMIDI's writer splits meta events into their own chunk, so test
files are built type 1 with a tempo chunk or written SingleTrack.
Waiting for user: understanding checks marked open in the log.
Unverified: player UI not opened in a browser; sequencer and FDD song mode
never ran on hardware (2 ms select lead, ramp after rests, CPU load).
Read first: docs/decisions/music-player.md, docs/FIRMWARE.md#music-player-sequencer,
firmware/include/song_sequencer.h, firmware/include/instruments.h,
../electromechanical-midi-thesis/docs/04_PLAN_BADAN.md (section "Ścieżka na urządzenie").
