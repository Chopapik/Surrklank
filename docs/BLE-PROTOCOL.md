# Surrklank BLE application protocol

The ESP32 is the GATT server and ASP.NET is the GATT client. Discovery and link
management happen outside these characteristics. The compatibility discovery
name is `EM-MIDI-IDF`; existing UUIDs remain stable. Firmware is flashed over
USB, not over BLE (see [firmware maintenance](FIRMWARE.md#maintenance-and-verification)).

## FFF1: commands and replies

Service `0xFFF0`, characteristic `0xFFF1` (Write / Read). A client writes one
ASCII command shorter than 64 bytes and reads the last reply (up to 512 bytes).
The backend serializes native exchanges through a device reservation; see
[application architecture](ARCHITECTURE.md).

| Command | Reply / purpose |
| --- | --- |
| `ATX ON`, `ATX OFF` | Explicit output request; refused during conflicting ownership; `ATX ON` replies `ERR PANEL` when the remote panel was not detected at startup |
| `ATX PREPARE` | Force OFF and reject ON until restart; refused while any FDD, LSM or HDD instrument plays |
| `INFO` | JSON snapshot with image `identity` (ELF SHA-256), `version`, `reset_reason`, ATX state and sequences; `service` reports service mode (absent in older images) |
| `BUS TEST ON`, `BUS TEST OFF` | Start/stop the bring-up chain wave; `ERR BUS BUSY` outside service mode, while the bus is not live (ATX OFF or PWR_OK LOW) or a drive is active |
| `SVC ON`, `SVC OFF` | Enter/leave [service mode](FIRMWARE.md#service-mode); ON replies `ERR SVC BUS OFF` without a live bus and `ERR SVC BUSY` while a drive or LSM motor is active or a batch is pending |
| `SVC FDD <1-12> <DS0\|DS1\|DS2\|MOTOR\|DIR> <0\|1>` | Latch one drive line; 1 = asserted (electrically LOW) |
| `SVC STEP <1-12> <1-200> <1-300>` | Issue N STEP pulses at f Hz on one drive, without TRACK0 checks |
| `SVC ACT <slot> EEP <0\|1>` | Wake/sleep one DRV8833 slot, 1–12 over the [chain map](WIRING.md#actuator-chain-map) (module = (slot − 1) / 4 + 1); a reserved slot (no DRV8833) is refused with `ERR SVC INVALID`; sleeping coasts both bridges; `ERR SVC LED TEST` while the LED test runs |
| `SVC ACT <slot> <A\|B> <COAST\|FWD\|REV\|BRAKE>` | Set one bridge (A = IN1/IN2, B = IN3/IN4); FWD/REV return to COAST after 2 s |
| `SVC LEDTEST <0-3>` | [LED board](WIRING.md#running-led-boards) test with every slot asleep: 0 off, 1 running light (HDD1–8, then LSM1–4, 250 ms each), 2 every LED on, 3 every LED blinking (1 s on, 1 s off); `ERR SVC BUSY` while BUS TEST runs |
| `SVC LEDSET <hex>` | Hold the LED board bits (bit 0 = HDD1 … bit 11 = LSM4, `000`–`FFF`) with every slot asleep, so a meter can read each 595 output; ends with `SVC LEDTEST 0`, `SVC OFF` or bus power loss; `ERR SVC BUSY` while BUS TEST runs |
| `SVC LINE <NONE\|CLK\|LATCH>` | During the LED test only (`ERR SVC LED TEST` otherwise): rewrite the frame, then hold the actuator-branch CLK or LATCH HIGH so a meter can find it on a board pin; module slots stay asleep because the test frame has no module bits; ends with `NONE` or when the LED test ends |
| `SVC STOP` | Release every service output (FDD lines HIGH, trains cancelled, slots asleep); `ERR SVC OFF` outside service mode |
| `SVC INFO` | JSON: `service`, `bus`, `asserted` (per drive, bits 1 DS0, 2 DS1, 4 DS2, 8 MOTOR, 16 DIR), `steps` (remaining per drive), `track0`, `write_protect` and `eep` masks (bit i = drive/slot i + 1), `installed` (slot mask without reserved slots; absent in older images), `bridges` (two letters per slot of the chain, reserved ones included: c, f, r, b), `faults` (ULT mask, −1 while the bus is not live), `bus_test`, `led_test` and `led_mode` (0 off, 1 running, 2 all, 3 blink, 4 `SVC LEDSET`; absent in older images) |
| `LSM PLAY <mask> <mHz> <ms>` | Start [LSM](FIRMWARE.md#lsm-laboratory) motors together (bit 0 = LSM 1 … bit 3 = LSM 4, on the slots of the [chain map](WIRING.md#actuator-chain-map), pitch 1000–300000 mHz = two steps per period, 1–60000 ms, coil drive from `LSM DRIVE`); `LSM OK`, `ERR LSM BUSY` (bus not live, service mode, BUS TEST, ATX lock refused during maintenance preparation), `ERR LSM FAULT` (ULT LOW on a chosen slot), `ERR LSM INVALID`; the LSM LED lights while its motor plays |
| `LSM STOP <1-4>`, `LSM STOPALL` | Put one/all LSM slots to sleep; `LSM OK` |
| `LSM DRIVE`, `LSM DRIVE <WAVE\|FULL>` | Read (`LSM DRIVE WAVE`/`LSM DRIVE FULL`) or store and apply the [coil drive](FIRMWARE.md#lsm-laboratory) of every later LSM tone, also without a live bus; `LSM OK`, `ERR LSM ACTIVE` while any instrument is active, `ERR LSM STORAGE` when NVS fails, `ERR LSM INVALID` |
| `LSM INFO` | JSON `{"lsm":[…]}`, four entries with `state` (idle, playing, stopped, error), `error` (none, fault, power_lost), `frequency_hz`, `duration_ms`, `elapsed_ms`, `steps` |
| `HDD PLAY <mask> <mHz> <ms>` | Start one tone on [HDD](FIRMWARE.md#hdd-laboratory) coils together (bit 0 = HDD 1 … bit 7 = HDD 8, 1000–500000 mHz, 1–60000 ms) |
| `HDD PUSH <ms>,…` | Hit strength of HDD 1–8: eight push times of 1–2000 ms, kept until restart |
| `HDD TONE <us>,…` | Longest tone push of HDD 1–8: eight values of 400–5000 µs, kept until restart (5000 after it) and not reported by `HDD INFO`, because the reply has no room; the backend sends it before every `HDD PLAY` |
| `HDD HIT <mask>` | One hit on each chosen drive; `ERR HDD FREE` if one has no rubber |
| `HDD BEAT <bpm> <bars> <32 hex>` | Play a 16-step pattern: 1–999 BPM, 1–999 bars, four uppercase hex digits per drive, HDD 1 first, highest bit = step 1, `0000` = drive not used; `ERR HDD FREE` if a drive with steps has no rubber |
| `HDD DIR <1-8> <FWD\|REV>` | Store and apply one drive's push direction, also without a live bus; `ERR HDD ACTIVE` while any instrument is active, `ERR HDD STORAGE` when NVS fails |
| `HDD ARM <1-8> <RUBBER\|FREE>` | Store and apply whether one drive has a rubber band (`FREE`: two-way tone, no hits), same rules and errors as `HDD DIR` |
| `HDD STOP <1-8>`, `HDD STOPALL` | Land a tone softly, end a hit or beat drive at once |
| `HDD INFO` | JSON lists for HDD 1–8: `state` (idle, playing, landing, beat, hit, stopped, fault, power_lost), `frequency_hz`, `duration_ms`, `elapsed_ms`, `push_ms`; `reversed` and `free` (bit masks, bit 0 = HDD 1) and `beat` with `active`, `bpm`, `bars`, `step` (steps started) |
| `FDD SELECT <1-12> <DS0\|DS1\|DS2>` | Store and apply one drive's select line; echoes the command, `ERR FDD BUSY` while a drive is active or a batch is pending, `ERR FDD STORAGE` when NVS fails, `ERR FDD INVALID` |
| `PLR BEGIN <notes>` | Start a [song upload](#fff3-song-plan-upload) of 1–65536 notes: forgets the old song; `PLR OK`, `ERR PLR BUSY` while a song plays or pauses, `ERR PLR MEMORY` when the image has no `song` flash partition, `ERR PLR INVALID` |
| `PLR END <crc32 hex>` | Finish the upload: `PLR LOADED <notes> <length ms>`, or `ERR PLR` + `IDLE`, `OFFSET` (a lost FFF3 write), `SIZE`, `CHECKSUM`, `FORMAT`, `STORAGE` (a flash write failed), `MEMORY` (the partition could not be mapped), or a [sequencer](FIRMWARE.md#music-player-sequencer) refusal (`ORDER`, `DEVICE`, `VOICE`, `VALUE`, `LENGTH`, `OVERLAP`) |
| `PLR PLAY` | Start the loaded or finished song, or resume a paused one; `PLR OK`, `ERR PLR EMPTY`, `ERR PLR STATE`, `ERR PLR BUS` (bus not live, another mode owns the instruments, ATX lock refused) |
| `PLR PAUSE`, `PLR RESTART`, `PLR STOP` | Pause; back to the start without parking (panel PREV); end the song and park its FDD. `PLR OK`, or `ERR PLR STATE` for PAUSE and RESTART outside playing/paused; STOP always `PLR OK` |
| `PLR INFO` | JSON `player_version` (1), `state` (empty, loaded, preparing, playing, paused, done, error), `position_ms`, `length_ms`, `count`, `started`, `refused`, the upload's `received`/`expected` bytes and `uploading`, and why the song last ended in error: `fault` (none, homing, hold, drive, power), `fault_device` (the FDD that failed, 0 = none) and `fault_error` (its engine error: track0_missing, track0_stuck, return_timeout, timing, aborted, power_lost, prepare_timeout, none) |
| `PING <digits>` | Matching `PONG <digits>`; initiated manually |
| `LAB BEGIN <batch> <mask>` | Reserve one pending batch; bit 0 selects FDD 1, bit 11 FDD 12 (mask 1–4095) |
| `LAB SET <batch> <device> <mHz> <ms>` | Stage frequency and duration for one member |
| `LAB PREPARE <batch>` | Home/check every staged member; no musical start |
| `LAB COMMIT <batch>` | Start all members only if every member is ready |
| `LAB ABORT <batch>` | Cancel this pending batch and park its active members |
| `LAB STOP <device>`, `LAB STOPALL` | Stop and park one/all drives; also cancel affected preparation |
| `LAB INFO <device>` | JSON telemetry for one FDD, numbered 1–`fdd_count` |

SVC commands other than `SVC INFO` reply `SVC OK` on success; outside service
mode the output commands reply `ERR SVC OFF`, and a malformed or out-of-range
command `ERR SVC INVALID`. HDD commands
reply `HDD OK`, `ERR HDD BUS` (bus not live, service mode, BUS TEST, ATX lock
refused during maintenance preparation),
`ERR HDD BUSY` (the drive is doing something else or its coil still rests),
`ERR HDD LOAD` (independent tones above 500 Hz in sum), `ERR HDD FAULT` (ULT LOW
on a chosen slot) or `ERR HDD INVALID`. Other refusals: `ATX ON` replies
`ERR MAINTENANCE` once the maintenance lock is set (until restart) and
`ATX OFF` replies it while instruments are active,
`ATX PREPARE` replies `ATX OFF` or `ERR LAB BUSY`, and an unknown command
replies `ERR COMMAND`.

FFF1 is a request/reply command channel. BLE connection, disconnection and
discovery are link operations, not FFF1 commands.

`INFO` also reports `pwr_ok` and `pwr_ok_sequence` (debounced GPIO36 PWR_OK:
measured main rails, not the GPIO19 request; the sequence matches FFF2 type 5),
`bus_test`, `actuator_faults`: a DRV8833 ULT bit mask (bit k = actuator module
k / 4 + 1, slot M(k % 4 + 1)) or `null` while the bus is not live, and
`select_lines`: one digit per FDD, the DSx index (for example
`"111111111111"`, all DS1), compact so INFO stays within the 512-byte reply,
`panel` (remote panel detected and still answering), `i2c` (panel bus idle
state at startup, see [remote panel](FIRMWARE.md#remote-panel)), `service`
and `fdd_count` (12 for three FDD modules). While a client is connected it
also carries the link's `interval_us` and `latency`. A client treats a missing `fdd_count` as 8, the drive
count of older images. The worst case is now about 508 of 512 bytes, so a
further INFO field needs a different home. With
no actuator module connected every slot reads as a fault. `bus_test`,
`actuator_faults` and `select_lines` have no FFF2 events; the backend reads
INFO after its own commands and after each PWR_OK event. While the bus test
runs, `LAB BEGIN` is rejected.

`INFO` advertises `laboratory_version: 1` when Laboratory is supported. LAB
commands reply `LAB OK` or `ERR LAB BUSY OR INVALID`; `LAB INFO` returns JSON.
Batch IDs are nonzero 32-bit integers. A pending batch has a 30-second lease;
expiry faults its members without starting them. BEGIN rejects overlap with
active devices or another pending batch. ABORT only affects the matching
pending batch, never an older committed batch. See [motion semantics](FIRMWARE.md#fdd-laboratory).

## FFF3: song plan upload

Service `0xFFF0`, characteristic `0xFFF3` (Write Without Response), for the
music player only. One upload is `PLR BEGIN <notes>` on FFF1, then the plan
bytes as FFF3 writes, then `PLR END <crc32>` on FFF1. Each write is a 4-byte
little-endian byte offset followed by up to MTU − 7 plan bytes; writes must
arrive in order, and the first write that does not continue where the last one
ended makes `PLR END` reply `ERR PLR OFFSET`, because a write without response
has no reply of its own. The backend reads `PLR INFO` (`received`) after every
4 KB, so a lost write shows at once.

The plan (`firmware/include/song_plan.h`, `Plan/PlanEncoder.cs`) is an 8-byte
header, format `u16` = 1, record size `u16` = 12, note count `u32`, then one
12-byte record per note sorted by start: `start_ms u32`, `value u32` (mHz for
a tone, strength 1–10 for a hit), `length_ms u16` (0 for a hit), `kind u8`
(bits 0–1 instrument 0 FDD, 1 LSM, 2 HDD; bit 4 hit), `device u8`. The CRC is
the standard CRC-32 (zlib) over every byte. The ESP32 decodes records while
they arrive and writes them to its `song` flash partition (16 bytes a note),
so it keeps no raw copy and RAM holds one 4 KiB block; a failed flash write
makes `PLR END` reply `ERR PLR STORAGE`. The firmware forgets the song at
reset. A format other than 1 is refused with `ERR PLR FORMAT`.
FFF3 throughput on macOS/SimpleBLE is not measured.

## FFF2: readable snapshot and notifications

Service `0xFFF0`, characteristic `0xFFF2` (Read / Notify). A read returns a JSON
snapshot. Compatible images advertise `events_version: 1` and `atx_sequence`. The backend reads FFF2 before subscribing to detect this
capability, subscribes, then requests a fresh `INFO` through FFF1. It never
reads FFF2 after subscription. On macOS, SimpleBLE's [read implementation](https://github.com/simpleble/simpleble/blob/main/simpleble/src/backends/macos/PeripheralBaseMacOS.mm)
waits for another notification when reading a notifying characteristic; an
idle stream may therefore leave that read pending.

FFF2 notifications carry typed binary state events. All frames fit in the
minimum 20-byte ATT value payload; multi-byte values are little-endian.

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | Protocol version `1` |
| 1 | 1 | Type: `1` ATX, `3` Laboratory state, `4` Laboratory parameters, `5` PWR_OK, `6` panel button |
| 2 | 4 | Unsigned sequence, per stream and boot |
| 6 | 1 | ATX: `0` OFF / `1` ON; total frame length 7 |
| 6 | 1 | PWR_OK: `0` LOW / `1` HIGH; total frame length 7 |
| 6 | 1 | Panel button: `1` PREV, `2` PLAY, `3` STOP, `4` NEXT, `5`–`7` spare; total frame length 7 |

ATX events follow GPIO19 output changes from FFF1 commands or the GPIO13
button. PWR_OK events follow the debounced GPIO36 level (about 50 ms) and have
their own sequence; a PWR_OK loss also ends active drives (see
[firmware](FIRMWARE.md#fdd-laboratory)). Panel button events have their own
sequence; the backend drops them for now (see
[remote panel](FIRMWARE.md#remote-panel)). The button is sampled and debounced locally every 10 ms. Type `2` was
the BLE OTA flash state and is no longer sent; the backend drops it.

`DeviceState` merges INFO snapshots and notifications under the BLE session
lock. It rejects malformed, unknown-version, duplicate and older frames, and
ignores callbacks from an old session. Unsigned 32-bit sequences are compared
with wrap-around and reset on a new BLE session/boot. A delayed snapshot cannot
replace a newer accepted event.

Notifications have no application acknowledgment, so intermediate events are
not guaranteed to arrive. On link loss, ATX and device flash state become
unknown; reconnect resubscribes and synchronizes them. Explicit ATX commands
are followed by one INFO snapshot. A detected sequence gap queues one INFO
refresh after any ongoing maintenance, outside the notification callback. If
refresh fails, the backend disconnects and marks state unknown. A final lost
physical-button event followed by silence cannot be detected by this scheme;
there is no strict freshness bound until reconnect. There is no periodic ATX
read.

## Laboratory FFF2 events

Both Laboratory frames are 20 bytes. They share a per-device sequence and
are merged independently by type, so parameters cannot overwrite newer state.

| Offset | Type 3: state | Type 4: parameters |
| --- | --- | --- |
| 0–1 | Version `1`, type `3` | Version `1`, type `4` |
| 2–5 | Device sequence, uint32 | Same sequence, uint32 |
| 6 | Device 1–12 | Device 1–12 |
| 7 | Phase, uint8 | Frequency in millihertz, uint32 (7–10) |
| 8–11 | Batch ID, uint32 | Duration in ms, uint32 (11–14) |
| 12 | Error, uint8 | Return STEP count, uint16 (15–16) |
| 13 | Flags, uint8 | Estimated position, int16 (17–18); negative means unknown |
| 14–15 | Issued STEP count, uint16 | Reserved byte 19, zero |
| 16–19 | Elapsed playing time in ms, uint32 | — |

Phase codes: 0 unknown, 1 staged, 2 homing, 3 checking_out, 4 checking_return,
5 ready, 6 playing, 7 parking, 8 parked, 9 error, 10 stopped (duration elapsed;
head remains in place until the next preparation).
Flags: bit 0 TRACK0 valid, bit 1 TRACK0 active, bit 2 left TRACK0 during the
outward leg, bit 3 direction toward zero. Error codes: 0 none, 1 TRACK0 not
confirmed, 2 TRACK0 did not release, 3 return limit, 4 scheduling deadline,
5 batch aborted, 6 power request lost, 7 preparation lease expired.

`LAB INFO n` carries the same fields as named JSON: `device`, `sequence`,
`batch`, `state`, `frequency_hz`, `duration_ms`, `elapsed_ms`, `track0`,
`left_track0`, `toward_zero`, `steps_issued`, `return_steps`, `position_estimate`
and `error_code`. The backend adds `device_type: "fdd"` and a human-readable
`message` in the browser envelope. TRACK0 is the last sampled input; position
and STEP counts are estimates/issued commands, not measured head displacement.

Firmware pushes changed state plus a refresh every 250 ms while any drive is
active and every second when idle. A later push repairs a lost final
Laboratory event. These are device-originated snapshots, not backend polling.
A Laboratory sequence gap does not trigger reconciliation, because each frame
is a full snapshot and the next push repairs it; with 12 drives the idle pushes
alone are 24 notifications per second, some are dropped, and refreshing on every
gap kept the device reserved and the link unstable. An explicit command or an
uncertain outcome can cause one FFF1 reconciliation. Reconnect reads every `LAB INFO` snapshot (1–`fdd_count`) after
subscription. No Laboratory code reads subscribed FFF2.

## Compatibility and browser boundary

An older image without `events_version` remains readable through INFO but
publishes no FFF2 events. Images advertising event version 1 require a successful FFF2
subscription. The backend translates device state into JSON snapshots on the
browser's existing `/ws`; its socket remains open while the ESP32 reboots.

## Laboratory timing v1

Timing is an additive FFF1 extension; existing FFF2 frames and UUIDs are unchanged.
`LAB CLOCK` returns `timing_version: 1`, a boot-scoped random uint32
`esp_boot_id`, `event_cursor`, `esp_receive_time_us`, and `esp_send_time_us`.
The receive stamp is taken on entry to the Laboratory command handler; the send
stamp is taken before reply formatting, not on-air transmission. Both use
`esp_timer_get_time()`. The exchange includes native transport and reply work.
The boot identifier distinguishes restarts probabilistically; it is not a persistent identity.

`LAB EVENT <cursor>` returns the oldest retained event newer than the cursor,
plus `esp_boot_id` and `latest`. `event` is null when none remains. Events contain
`event_sequence`, `device`, `batch`, `state`, `toward_zero`, `esp_event_time_us`.
The fixed ring retains 128 phase/direction/batch changes across all FDDs.
A first returned sequence greater than cursor+1 means records were overwritten.
No per-STEP events are emitted. Sequence wrap is outside timing v1's supported
capture lifetime; restart or a cursor ahead of latest requires a new capture.

Events are captured under the engine lock: command-side transitions after command
execution; worker transitions after output update (or pin release). These are
software observation times, not exact latch-edge, sensor-motion or audio times.
Only bounded memory operations occur in the motion path; replay is request-driven.
Older firmware rejects the extension without changing motion commands.

`POST /api/laboratory/clock` performs one reserved clock exchange.
`POST /api/laboratory/events?after=N` drains up to 128 retained events under one
native reservation and returns `type: laboratory_timing`, `clock`, `after`, `next`,
`gap`, and `events`. Local Origin is required, as for play/stop. Busy is 409;
unsupported timing, malformed replies, disconnection or reboot during replay is 503.
The envelope is also published on `/ws` after replay and on subsequent snapshots.
It is retained history, not a continuously pushed live event stream: consumers
must refresh through the endpoint, deduplicate by boot/sequence, and never treat
socket arrival as event time. Clock stamps are ESP boot-relative microseconds;
backend-created notifications do not acquire fabricated ESP timestamps.
