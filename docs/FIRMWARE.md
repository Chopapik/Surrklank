# Surrklank firmware and maintenance

## Build and dependencies

Firmware uses PlatformIO `espressif32@6.12.0` with ESP-IDF 5.5. It does not use
Arduino. Espressif's `ble_conn_mgr`, `ble_services` and `ble_ota_raw` components
are pinned to commit `5fbb2597b88f21ec41e952f81292ccd6ae569761` in
`firmware/src/idf_component.yml`. Component-manager downloads are generated
dependencies, not application source.

```sh
pio run -d firmware -e esp32
for t in firmware/tests/test_*.py; do python3 "$t" || break; done
```

Each `firmware/tests/test_*.py` compiles production sources with a host C++17
compiler (`c++`), against GPIO/FreeRTOS/ESP-IDF stubs where needed, and runs
the matching `*_test.cpp` or embedded checks. `firmware/dependencies.lock`
records the component versions the build resolved. These commands
build/check locally and do not connect to a physical ESP32.
Physical USB or BLE OTA upload is a separate, explicitly authorized action.

`main.cpp` initializes ATX output before NVS, BLE and OTA. `atx_power.cpp`
initializes GPIO19 LOW, samples/debounces the GPIO13 button and owns the
maintenance lock. `ble_connection.cpp` advertises `EM-MIDI-IDF` through the
official connection manager and implements FFF1 commands and FFF2 state
notifications. See [BLE application protocol](BLE-PROTOCOL.md). The application
requests 251-byte BLE Data Length Extension and a 15 ms connection interval;
actual link parameters are observed, not assumed.

`ota_update.cpp` connects the official OTA profile to ESP-IDF flash and boot
APIs. Completed sectors enter a bounded FreeRTOS queue; flash writes happen
outside the BLE callback. A static 64 KiB buffer batches sequential writes at
erase-block boundaries. Session epochs discard queued data from an aborted
transfer. Queue/window sizes bound memory use. An incomplete transfer is
aborted on disconnect or timeout without selecting it for boot.

## Official BLE OTA transport

Service `0x8018` uses receive-firmware characteristic `0x8020` and command
characteristic `0x8022`. The backend subscribes to both notification streams
before START. The 20-byte command includes a little-endian opcode (START `1`,
STOP `2`), firmware size for START and CRC16-XMODEM at bytes 18–19. The command
ACK reports acceptance and the receiver's sector window. Firmware packets carry
sector index, packet sequence and data; the final packet of a sector contains
its CRC16-XMODEM. Sectors contain at most 4096 firmware bytes, with official
sector receipts. The sender introduces no separate data or credit protocol.

The sender uses one sector in flight, awaiting its receipt before sending the
next. This bounds receiver queue pressure during flash erase/write stalls.
After each full 64 KiB group it waits one second before the next group.
This pacing is not an acknowledgment of committed flash; final ready/identity
verification remains mandatory. SimpleBLE 1.2.0
reports the write-without-response payload length on macOS. Other platforms
use a 20-byte payload until their native behavior is verified; their OTA
throughput is unknown. An ACK means a sector was accepted into the application
queue, not written to flash. FFF2 and FFF1 INFO report committed flash bytes
and the same `idle`/`writing`/`ready`/`failed` stage mapping.

## Maintenance and verification

Before either upload, the client must confirm physical isolation: USB power
only, with ATX and register/instrument wiring disconnected. The backend
reserves the BLE device for the entire job, including work after HTTP 202.
On a connected ATX-capable image it sends `ATX PREPARE`, reads INFO and requires
OFF. The firmware also forces OFF at OTA START; ON commands and button presses
remain blocked until ESP32 restart, including after a failed transfer. An
unreachable device or older image cannot be switched off over BLE; physical
isolation is essential. See [wiring](WIRING.md) and [ownership](ARCHITECTURE.md).

USB provisioning selects a CP2102 port, releases the BLE connection and runs
PlatformIO's upload target, writing bootloader, partition table and application.
BLE OTA builds the current application and transfers it to the inactive slot.
The sender waits for ESP32 flash `ready` (15 s deadline on subscribed FFF2),
then reads one FFF1 INFO snapshot to verify `ready` and zero error. If the event
is missing but the link remains usable, it attempts one INFO reconciliation
with a fresh 10 s cancellation budget. A known flash error fails the job; an
unresolved result is `uncertain` and the image is never resent automatically.
If a sector-receipt timeout occurs after the device has finished flashing,
one INFO reconciliation checks `ready`, zero error and the complete image byte
count before proceeding to reboot. A missing receipt alone does not prove that
flash failed; incomplete or unconfirmed results do not trigger image replay.
An older image without FFF2 notifications uses bounded legacy ready reads for
its first update.

After BLE flash validation, the backend requests REBOOT. Both upload modes
reconnect and compare the running image identity with the image that was
written, verify a PING/PONG exchange, and confirm any trial image before
reporting `complete`. USB reads the identity back from `firmware.bin` after the
upload, because the upload target rebuilds and relinks before it flashes, so
the earlier build sha no longer describes the device. Progress reaching 100%
alone is not success. The ESP-IDF partition table has `ota_0`, `ota_1` and
`otadata` with rollback enabled; an unconfirmed trial rolls back after 60
seconds. If both application slots are unusable, physical USB recovery is
required. The accepted BLE transfer target is at most 60 seconds, not a
guarantee on every host or radio link.

The browser has no manual upload-cancel action. Closing it does not cancel the
server job. Shutdown cancels owned work; a cancelled or failed operation must
be inspected before retry because boot selection may already be committed.
Native SimpleBLE calls may not stop immediately when a cancellation token
expires. The reservation stays owned until an in-flight call returns; it is
never released by a wrapper timeout while native work continues.

Maintenance events and PlatformIO output are written outside Git under the
system temporary directory's `surrklank-idf/`. Firmware does not enable Secure
Boot, flash encryption, signed-image authorization or anti-replay protection,
and does not change eFuses. Private legacy signing keys remain outside Git.
Maintenance is rejected while any instrument plays (the ATX lock in
[Firmware layers](#firmware-layers)); OTA START also checks this firmware lock.
Stop and finish parking before maintenance.

## Firmware layers

The firmware has three layers, so a new mode (the Music player) reuses
the instruments instead of copying their checks:

| Layer | Files | Owns |
|---|---|---|
| Modes | `laboratory_mode.cpp` (`LAB`, `LSM`, `HDD`), `service_mode.cpp` (`SVC`, `BUS TEST`), `player_mode.cpp` (`PLR`, FFF3 upload) | FFF1 text to instrument calls and back to the reply text; the player also keeps the song plan in RAM |
| Instruments | `instruments.cpp` over `fdd_engine`, `lsm_engine`, `hdd_engine`, `song_sequencer`, `service_bench` | the engines, the song sequencer, the start gate, the instruments owner, the ATX lock, stored drive settings, FDD reports and history |
| Platform | `motion_bus.cpp`, `atx_power`, `ble_connection`, `ota_update`, `drive_settings`, `led_boards` | 595/165 bus, motion task, bus power, ULT faults, LEDs, BLE, OTA |

- Calls go down only: modes call `instruments::`, never an engine, because a
  second copy of the start gate in another mode would drift from the first.
  The motion task calls the instrument hooks (`tick_song`, `tick_fdd`,
  `tick_actuators`, `after_pass`) each pass.
- The start gate (`instruments.cpp`) needs a live bus, no bring-up test, a
  mode that may own the instruments, no ULT fault on an LSM slot, and the ATX
  lock. Stops pass no gate and work in any mode.
- One owner at a time: `idle`, `laboratory`, `player` or `service`.
  Laboratory owns while something plays and returns to `idle` when every
  instrument is idle; the player owns from its start until the song is over and
  its drives are parked, rests included; Service owns from `SVC ON` to `SVC OFF`, bus power
  loss or BLE disconnect.
- Every start (FDD BEGIN, LSM PLAY, HDD PLAY/HIT/BEAT) claims the ATX
  instruments lock and it ends only when every instrument is idle, so ATX OFF
  and OTA preparation wait for the last tone of any instrument.
- `motion::Guard` is one recursive lock over everything the motion task
  touches, because service mode composes several instrument calls under one
  guard for a whole command.

## FDD Laboratory

`fdd_engine.cpp` owns platform-independent drive state and pulse scheduling;
`motion_bus.cpp` owns the ESP-IDF task, GPIO and 595/165 transfer, and
`instruments.cpp` drives the engine from it. One scheduler
maintains a full FDD output frame, preserving the other drives when one
changes. The implemented mapping is the PCB module wiring in
[WIRING.md](WIRING.md): three chained FDD modules (FDD 1-12) form a 72-bit 595
frame (six outputs per drive, bit 0 = module 1 U2 QA, shifted last) and a
24-bit 165 read (module 1 first, TRACK0 on even inputs, WRITE PROTECT on odd
inputs, unused). `fdd::Frame` keeps one 24-bit word per module, because 72
bits do not fit one uint64_t and the ESP32 toolchain has no 128-bit integer.
Firmware always drives three modules; a drive that is not connected fails
preparation with TRACK0 not confirmed. Shifting 72 bits takes about 1.5 times
as long as the former 48-bit frame (about 150 us instead of 100 us with the
unchanged 1 us setup and clock delays, kept as margin for 50-100 cm ribbons),
and a STEP pulse spans two frames.
`fdd_engine.h` holds this bit map. The select line of each drive
(`Engine::select`, DS0/DS1/DS2, DS1 by default) is a runtime setting that
`drive_settings.cpp` loads from NVS (namespace `surrklank`, key `select`) at
startup; MOTOR and unused select lines stay HIGH. FFF1 `FDD SELECT` stores a
new line in NVS before it takes effect and is refused while any drive is
active or a batch is pending, because a change would deselect a moving or
prepared drive. A change invalidates that drive's position, since it usually
means another drive or jumper setting, so the next start homes it first. An idle drive has every select line HIGH, so a
change has no electrical effect until that start. The
earlier hand-wired assembly (commit `30f4cbc`) is not supported by this firmware. DIR HIGH
means toward TRACK0 in this software profile; the selected DSx LOW selects the
drive. SELECT is
asserted before preparation, kept through playing/manual parking and released at a
terminal state. Each DIR change precedes the next STEP by at least 5 ms.

Preparation homes at 100 steps/s until TRACK0 is active, steps outward until
TRACK0 releases (at most four pulses), then returns until TRACK0 activates.
Both transitions are required; a stuck LOW input is not accepted as a working
sensor. Every member must pass before COMMIT starts a batch. Preparation can
move a head even if another member eventually fails. An absent HIGH input
cannot distinguish an unplugged sensor from a missing drive, power or wiring
fault; the error says TRACK0 was not confirmed.

During playing, a drive receives 70 outward STEP commands and then returns
until TRACK0 is active. The return is not forced to 70 commands. Head position
is only estimated from issued pulses; reaching a pulse limit never counts as
successful parking. Per-drive duration starts at COMMIT and is timed on ESP32;
preparation is additional time. Duration expiry finishes the current STEP pulse
and enters `stopped`, releasing SELECT without returning the head to TRACK0.
Position and issued counts remain unchanged until the next start, which homes
and checks the drive again. Manual STOP still completes the current pulse and
parks at 100 steps/s.

The implementation profile permits 1–300 STEP pulses/s for 1–60000 ms.
For requests of 200 steps/s or higher, playing uses a high-rate startup profile:
it starts at 100 steps/s and ramps linearly in frequency over the first eight
issued playing steps of the whole tone. The ramp does not restart after a
reversal. Later traverses retain the requested cadence. High-rate playing uses
a 15 ms direction guard; lower-rate playing and preparation retain 5 ms.
The outward limit remains 70 commands and TRACK0 alone confirms a return,
with the unchanged 120-pulse limit. Startup and direction pauses lower the
whole-tone mean, so these recordings are not constant-rate trials for their
entire duration. Record firmware identity when comparing measurements.
Software timing diagnostics and successful completion do not establish the
absence of audible grain or faithful mechanical following of every command.
Each STEP is completed in the motion task: latch LOW, wait 30 microseconds,
then shift and latch HIGH.
The LOW interval includes that wait plus the HIGH-frame transfer and may be
extended by preemption; 30 microseconds is not a measured physical pulse width.
Homing/parking uses a 120-pulse or
two-second limit per seek phase. Playing returns also have a 120-pulse limit.
Late playing work beyond two current-profile periods faults rather than emitting
catch-up pulses. These values are software bounds, not measured accuracy or
a verified operating range for a particular FDD. Requested STEP frequency
does not guarantee an exact acoustic pitch; direction guards add pauses.

The 595 serializer uses one-microsecond DATA setup and CLOCK HIGH delays.
The 165 reader uses one-microsecond load/settle and clock half-period delays,
sampling QH before the first rising edge. These are configured delays;
they are software delays, not an electrical signal-integrity qualification.

A GPTimer alarm wakes the motion task every 100 microseconds through an ISR
notification. The motion task is pinned to CPU1 and creates/enables the timer
on that core; Bluetooth remains on CPU0 in this configuration. The callback
itself does not shift registers, acquire the engine mutex or send BLE data. STEP deadlines follow
an absolute per-drive cadence in whole microseconds (period = 10^9 / rate in
mHz, truncated), so small dispatch and register-transfer delays do not
accumulate into a lower average rate. The alarm only wakes the task: when the
earliest STEP deadline is at most 150 microseconds ahead, the task busy-waits
with the engine mutex held until that deadline, then reads sensors and latches
the frame. A constant-rate STEP train therefore has equal software intervals
instead of alternating between the two neighbouring multiples of 100
microseconds, as with the alarm alone (firmware 0.1.7); the mean rate is unchanged.
Measurements of earlier firmware include that alternation, so record the
reported firmware version with every measurement. The wait costs up to
150 microseconds of CPU1 time per STEP event and delays FFF1 laboratory
commands by the same bound. One iteration serializes all drives: a STEP due
while another drive's frame and 30-microsecond LOW hold are being written is
emitted after them, so drives with nearby deadlines still shift each other.
The wait sits before the sensor read and both frame writes, so every STEP
gets the same fixed latch offset and intervals stay equal with three modules
too. One STEP iteration, however, now takes about 0.3 ms of register work
plus up to 0.15 ms of waiting (450 us from wake to end on the fake clock of
`test_instruments.py`, counting only the configured delays), because 72-bit
frames are shifted twice and 24 sensor bits read. CPU1 therefore serves
roughly 2,000-3,000 separate STEP events per second: 12 drives at 300 Hz
(3,600 events per second) would exceed it and fault on late work, while
steps due together share one iteration. This is an estimate, not a
measurement; a faster shift (for example the SPI peripheral) is not
implemented. If dispatch is more than half a period
late, a fresh full period is scheduled to avoid a catch-up burst; playing delays
over two periods still fault. The LOW hold is referenced to the post-latch
timestamp and pulses are completed in the same motion iteration.
Task scheduling and BLE load can still delay edges; electrical accuracy is not
established by this scheduling rule.
The diagnostic build also records software latch intervals on the constant-rate
middle sections and STEP LOW durations. After a drive becomes stopped/error,
the lower-priority report task prints one `FDD_CADENCE` summary to UART. These
are internal timestamp observations, not independently measured pin edges;
printing occurs after the reported drive is terminal, outside the engine mutex. Opening the USB
serial port can reset this board, so bench capture opens it with ATX OFF before
connecting BLE and starting a trial.

The motion task completes all pending LOW pulses before releasing its mutex.
It hands snapshots to a fixed per-drive mailbox. A separate lower-priority task
copies and clears the mailbox under the mutex, then sends notifications outside
it. Slow BLE delivery can coalesce intermediate telemetry snapshots but cannot
block the motion task in a notification call. Phase/direction events remain in
the separate bounded event history. Task scheduling can still delay motion;
offline tests do not establish acoustic improvement or timing under radio load.
FFF2 telemetry and one-shot commands are
described in [BLE-PROTOCOL.md](BLE-PROTOCOL.md).

At startup the adapter drives the idle bus: /OE and /PL HIGH; DATA, CLK, LATCH
and CLK165 of both branches LOW. The bus is live only while ATX output is
requested ON and PWR_OK is HIGH: module logic is powered from the main rails,
which follow the request after a supply-dependent delay. `atx_power.cpp`
samples PWR_OK on GPIO36 every 10 ms and accepts a level after five equal
samples (about 50 ms). On entering the live state the adapter clocks 128 zeros
into the actuator branch (more than four modules plus a 16-LED board), latches
them, shifts an inactive FDD image and then enables the shared /OE. 595 output
registers power up in an undefined state, so this safe frame is written again
on every return of PWR_OK before /OE goes LOW.
Outside service mode and LSM tones every DRV8833 stays asleep (EEP LOW) and
coasting. FDD frames share CLK with the actuator branch but never pulse its
latch. When the bus stops being live (ATX OFF or PWR_OK lost) it returns to the
idle bus; active drives and a pending batch end in `error` with
`power_lost`, every position becomes unknown and no parking is attempted. The
ATX request stays ON after a PWR_OK loss, so a short dip does not switch the
assembly off; playback is started again after the rails return and homes
first. There is no pause: after a power loss the head position is unknown, so
a seamless resume is impossible at drive level. While the bus is not live,
`LAB BEGIN` is refused: the engine is not ticked then, so a pending batch could
never reach its lease timeout. While a drive is active, firmware rejects ATX
OFF/maintenance and ignores the GPIO13 button. ATX output is not a supply
measurement; PWR_OK is, and FFF2 event type 5 reports each accepted change.
Without the PWR_OK wire the bus never becomes live.

The same /PL and CLK165 pass reads both 165 branches: GPIO34 for the FDD
modules and GPIO35 for the `actuator::modules` (3) actuator modules. ULT
(D0–D3 of each actuator module) becomes the `actuator_faults` mask in INFO;
D4–D7, tied to GND, are ignored. With no actuator module on the branch, Q165
reads LOW through the mainboard pull-down, so every slot looks faulted; the UI
shows this as an actuator-chain diagnostic ("no response"). A 165 that keeps
its output LOW (for example with /PL held LOW, so QH stays on the grounded D7)
reads as faults on its own and every later module. A module missing further
down the chain is not detected: the previous module's 10 kΩ pull-up on its
chained Q165 (RN2) shifts in HIGH, which reads as "no fault". ULT reports over-current and
over-temperature, not an open or missing coil. Service mode and LSM tones put
a faulted slot to sleep; otherwise every DRV8833 is asleep anyway. The LSM and
HDD Laboratories ignore ULT for 5 ms after they wake a slot
(`actuator::ult_blank_us`), because a 40-minute test (2026-12-18) read ULT LOW
within 1 ms of the wake on slots of all three modules (LSM up to 14 of 20
plays, HDD hits 1–3 of 30) while the same slots stayed clean once awake in
service mode. Related TI drivers hold nFAULT LOW while waking; the DRV8833
datasheet (SLVSAR1E) does not say, and no scope trace exists. It gives tWAKE up
to 1 ms and holds nFAULT LOW for tOCP (1.35 ms) per over-current trip, so a
short over-current at the first coil would look the same; 5 ms covers both. The DRV8833 still shuts its
bridges down by itself on over-current or heat inside the window. With this
window and the LSM wake order below, a 10-minute rerun (image `ee00bf03…`,
2026-12-18) had no fault in 100 LSM plays, 200 HDD hits and 3 minutes with every
slot awake, and LSM and HDD played clean by ear in later user tests.
Service mode keeps reacting to every ULT read.
Whether ULT can report a fault while EEP holds the driver asleep is not
verified.

### Bring-up chain test

`BUS TEST ON` (FFF1, `POST /api/bus-test`, or the switch in the service
section) needs service mode, a live bus and no active drive; `LAB BEGIN` is
rejected while it runs. It runs only in service mode, because a test left
running outside any visible mode blinked the LEDs and blocked Laboratory without
explanation; leaving service mode ends it. The motion task then clocks a wave of eight ones and eight zeros
into both 595 branches, one CLK every 125 ms, and never pulses either LATCH.
Only the shift registers and their QH′ outputs change; drive lines and
DRV8833 inputs keep the latched idle frame. The bring-up LEDs D1–D3 on every
module (QH′ of U2–U4) blink at 0.5 Hz, each in the opposite phase of the
previous register. The first LED that does not blink, or blinks in the wrong
phase, marks where data stops. `BUS TEST OFF`, ATX OFF and maintenance end the
test, so re-enable it after every ATX ON before measuring: a reading taken
while it is off shows a static chain and looks like a fault. It checks the
serial data path only, not 595 outputs, pull-ups or the 165 chains. On the
first assembled FDD module the end of the chain (J11 pin 5) toggled at about
1 s with a multimeter.

Bring-up state (user report, 2026-12-06): the mainboard, the remote panel, two
FDD modules and one actuator module work. Drives on both FDD modules home and
play in Laboratory, and LSM motors on actuator module 1 play. Faults found on
the way were soldering faults (a GPIO32–GPIO33 short and open GPIO32/34
traces on the mainboard, a ULT fault on actuator slot M4), fixed by
re-soldering. These are the user's observations through the application, not
electrical measurements; FDD module 3 is not built.

Three-module actuator chain (2026-12-11, user observations through the app, not
measurements): the LED running test passes through all three actuator
modules, so the 595 path through them works. The ULT read does not: the
raw fault mask was `0xFF0` (modules 2 and 3 all LOW), later `0xF00` (module 3
all LOW). An open ULT input would read HIGH through its pull-up, so the
hypothesis is a missing CLK165 (pin 11) or a /PL (pin 9) stuck LOW on the 165
path from module 2 on. Until it is fixed, every LSM on module 3 is refused with
`ERR LSM FAULT`, and service mode puts an awakened module 3 slot straight back
to sleep, because firmware trusts ULT. The image with the current
[chain map](WIRING.md#actuator-chain-map) (identity `49e7ac0a…`) was uploaded
over USB with ATX OFF on 2026-12-11; nothing on module 3 has played yet.

The host tests exercise the real scheduling engine with simulated sensors,
missed head movement, unequal return counts, parallel batches and stop/fault
paths. The motion-task test runs every 1–300 Hz integer request and every
equal-tempered note C1–D4 on one drive under simulated 100-microsecond alarms
with dispatch latency and requires identical fake-clock latch intervals. They do not verify electrical levels, SELECT jumper configuration,
actual motor movement, STEP/DIR timing under BLE load or playback pitch.
The equal-interval wait arrived in firmware 0.1.8 on the hand-wired branch
and is part of the PCB firmware from 0.2.1; 0.2.0 lacked it.
Physical checks on FDD 1 and 2 of the hand-wired assembly confirm sensor
transitions, concurrent playing, independent STOP, STOP ALL and final TRACK0
parking at the tested frequencies (100, 110, 220 and 300 Hz). This is ESP32
telemetry evidence, not an external position, frequency or voltage
measurement. Those cadence observations were made with shorter frames and do
not carry over to the 72-bit PCB frame; repeat them on the modules. Other drives and disconnected-sensor
faults have not been exercised physically. Keep ATX OFF during uploads.

References: [Espressif BLE OTA example](https://github.com/espressif/esp-iot-solution/tree/5fbb2597b88f21ec41e952f81292ccd6ae569761/examples/bluetooth/ble_profiles/ble_ota),
[ESP-IDF OTA](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32/api-reference/system/ota.html).

### Service mode

Service mode is a deliberate bring-up tool: the user drives module outputs by
hand and reads raw inputs to find where a signal stops, at their own risk.
`service_bench.cpp` holds the platform-independent state (host test
`tests/test_service_bench.py`); `instruments.cpp` applies it inside the motion
task (`motion_bus.cpp`, which owns the frames, GPIO and lock), and
`service_mode.cpp` parses the commands. Commands are in
[BLE-PROTOCOL.md](BLE-PROTOCOL.md#fff1-commands-and-replies).

- Entering (`SVC ON`) needs a live bus and no active Laboratory drive or LSM motor; it is
  refused rather than stopping motion silently. `LAB BEGIN` is refused while
  the mode is on.
- The mode is not stored. ATX OFF or PWR_OK loss, BLE disconnect and ESP32
  reset end it, because a forgotten mode surviving a restart is what happened
  with BUS TEST; after the bus returns, the idle frame applies and the user
  enters again.
- FDD: SELECT (DS0/DS1/DS2), MOTOR and DIR are latched levels; STEP is a train
  of 1–200 pulses at 1–300 Hz with no TRACK0 check and no 120-pulse seek limit.
  The per-command cap stays, because a head at its mechanical end keeps
  hammering it and one click must not grind without end. WRITE DATA and WRITE
  GATE still have no output. The UI has no DIR switch: its "back" and
  "forward" buttons set DIR before each train, because an unchecked DIR
  silently meant "outward" and read as "no direction" during bring-up.
- Actuators: per slot EEP and per bridge coast/forward/reverse/brake, slots
  1–12 over the whole [chain map](WIRING.md#actuator-chain-map), HDD and LSM slots
  (a DRV8833 without an instrument) included, because service mode is where
  they are tried before they get a role; a reserved slot (no DRV8833) is refused with `ERR SVC INVALID` and shown as reserved in
  the UI (`installed` mask in `SVC INFO`). Forward
  and reverse return to coast after 2 s, because a constant current heats an
  LSM or VCM coil and a forgotten switch would burn it; brake carries no supply
  current and is not limited. A ULT fault on an awake slot puts it to sleep at
  once, so an empty actuator branch or a broken 165 return (read as faults)
  keeps its slots asleep.
- Actuator frames shift 128 bits on the actuator DATA (leading zeros, then the
  16 LED board bits and 24 bits per actuator module, 88 in all as
  `actuator::Frame`) and pulse only
  the actuator LATCH; the FDD branch shifts zeros on the shared CLK without its
  LATCH, and the next FDD write shifts its full frame again. A frame is shifted
  only when it differs from the last latched one.
- `firmware/include/actuator_map.h` holds the
  [chain map](WIRING.md#actuator-chain-map): `actuator::modules` (3) sets the
  slot count, the ULT read and where the LED boards' bits start, because a
  counted but missing module, or a missing count, would shift bits into the
  wrong register; `slot_use` marks each slot reserved, HDD or LSM,
  and `hdd_slot` and `lsm_slot` say which slot drives which instrument. Change it and rebuild when drivers or modules move.
- LED test (`SVC LEDTEST 1`): a running light over the
  [LED boards](WIRING.md#running-led-boards), HDD1–8 then LSM1–4,
  250 ms each; `SVC LEDTEST 2` lights every LED and `3` blinks them all
  (1 s on, 1 s off), to check brightness and power at the full LED load, with every slot asleep and `SVC ACT` refused, so it checks every
  LED, both 595s and both ribbons without driving a coil. It excludes BUS TEST,
  whose wave never latches, and ends with `SVC LEDTEST 0`, leaving service mode
  or bus power loss. `SVC LEDSET <hex>` (`POST /api/service/led-set {"mask":…}`)
  holds fixed LED bits under the same rules instead, because a 250 ms step is
  too short to read a 595 output with a multimeter. `SVC LINE CLK|LATCH`
  (`POST /api/service/line`) then holds one of those lines HIGH, because a
  multimeter cannot see their 1 µs pulses; only in the LED test, whose frame
  keeps every module slot asleep.
- Outside the test the LEDs follow the latched module frame
  (`led_boards.cpp`, host test `tests/test_led_boards.py`): a bridge LED lights
  while IN1 XOR IN2 (or IN3 XOR IN4) and 50 ms after, so short pulses stay
  visible; an LSM LED while either bridge of its slot drives, because wave
  drive alternates them. Each HDD LED follows its own bridge.
- Raw inputs: the backend reads `SVC INFO` every 500 ms while the mode is on
  instead of a new FFF2 event, because 24 idle Laboratory notifications per
  second already lose frames.

Host tests cover the bench (levels, STEP train cadence and cap, actuator bit
order, 2 s coast, ULT sleep, release) and the motion-task integration (BUS TEST
and LAB BEGIN gating, ATX OFF ending the mode, latched service lines, LED test
frames and the LSM LED hold). The BLE disconnect path, every physical output and
the LED boards themselves are not tested yet.

## LSM Laboratory

`lsm_engine.cpp` plays the optical-drive steppers (LSM 1–4) on the slots of
`actuator::lsm_slot`: LSM 1–4 on actuator module 3 M1–M4
([chain map](WIRING.md#actuator-chain-map)); modules 1–2 belong to
the [HDD Laboratory](#hdd-laboratory); host test
`tests/test_lsm_engine.py`. Commands are `LSM PLAY/STOP/STOPALL/INFO` in
[BLE-PROTOCOL.md](BLE-PROTOCOL.md#fff1-commands-and-replies). It is separate from
FDD batches: no preparation or COMMIT, and FDD drives and LSM motors may play
at the same time.

- The motors are mounted without a carriage or end stop, so a tone turns the
  shaft one way for its whole duration and there is no homing or position.
- `LSM PLAY <mask> <mHz> <ms>` starts every chosen motor together at one
  frequency (1–300 Hz, 1–60000 ms); a playing motor restarts. It is refused without
  a live bus, in service mode, during BUS TEST or OTA preparation
  (`ERR LSM BUSY`), and when a
  chosen slot reads ULT LOW (`ERR LSM FAULT`), which also catches an actuator
  branch with no module connected, but not a module missing at the end of the
  chain (see the ULT read above). `SVC ON` is refused while a motor plays, so the two owners
  of the actuator outputs never overlap.
- The frequency is the heard pitch: two steps per period (2–600 steps/s),
  because one motor stepped at 300 steps/s tuned to 150 Hz on a guitar tuner
  (one observation, 2026-12-06): wave drive alternates the A and B coils and
  the two are never identical, so the sound repeats every second step.
- Wave drive: one bridge at a time, A+, B+, A−, B−, on an absolute cadence, because DRV8833 modules have no current limit and wave
  drive halves coil dissipation of two-phase drive; a bare motor needs no
  torque. Coil heating at 5 V over a 60 s tone is not measured.
- `LSM DRIVE FULL` stores two-phase full step for every later tone: both
  bridges on, A+B+, A−B+, A−B−, A+B−, as the archived electromechanical-midi
  `Sled` drove them; `LSM DRIVE WAVE` returns to wave drive, the default.
  `drive_settings.cpp` keeps it in NVS (key `lsm_drive`). A change is refused
  while any FDD, LSM or HDD is active, because the flash write stalls the motion
  task. FULL doubles coil dissipation with no current limit; two steps per period
  are kept and pitch under FULL is not checked with a tuner. It did not remove
  the gritty sound it was tried for (user by ear, 2026-12-18). `LSM INFO` does
  not report the drive, because the worst-case reply would exceed 512 bytes;
  the backend reads `LSM DRIVE` once per BLE session and after a change.
- EEP rises first with every IN LOW; the first coil follows after the 1 ms
  DRV8833 wake time and the first step one period later, because energizing a
  coil during the wake made the wake ULT glitch above far more frequent (LSM
  faults 25–70 % of plays, HDD hits, which push after the wake, 3–10 %). Duration expiry, `LSM STOP`, the panel STOP button, a ULT
  fault (state `error`, `fault`) and bus loss (`power_lost`) put the slot to
  sleep with every IN LOW. Late work starts a fresh period instead of a burst.
- Each step change rewrites the 128-bit actuator frame (about 0.3 ms with the
  1 us delays), after the FDD frames of the same iteration so FDD timing is
  unchanged; motors due together share one frame. Four motors at 300 Hz (2,400
  frames/s) would take roughly 70 % of CPU1; late steps resync and
  lower the pitch, and heavy FDD and LSM playing together may fault FDD
  drives on late work. This is an estimate, not a measurement.
- State is not in INFO (it has no room) nor in FFF2 (it already drops frames):
  `LSM INFO` returns all four motors and the backend reads it every 500 ms
  while one plays.

Host tests cover the engine (validation, wave sequence, cadence, late resync,
expiry, stop, fault, power loss) and the motion-task integration (fault and
service-mode refusals, latched frames, INFO size). LSM motors played on actuator
module 1 under the earlier one-module map (user report, 2026-12-06); on module 3
they are not tested yet, and pitch after the two-step change and coil heating
are not measured.

## HDD Laboratory

`hdd_engine.cpp` plays the head voice coils of eight hard drives on the slots
of `actuator::hdd_slot`, one DRV8833 bridge each
([chain map](WIRING.md#actuator-chain-map)); host test
`tests/test_hdd_engine.py`. Commands are `HDD …` in
[BLE-PROTOCOL.md](BLE-PROTOCOL.md#fff1-commands-and-replies). Nothing in this
section is measured yet. User observations (2026-12-18): arms move with a
700 ms push (a stiff rubber only ticks, a loose one lets the arm run to the far
stop), and hits and beats play without faults. Pitch, loudness, the soft
landing and coil heating are still design assumptions.

- The coil only pushes the arm away from its parking stop. A rubber band pulls
  it back whenever the coil lets go, so the arm parks by itself on STOP, a
  fault or power loss. There is no position sensor, and without the rubber
  the arm would drift during a tone with nothing to hold or park it.
- **Coil direction** (`HDD DIR`) is set per drive, because the coil wires may
  be crimped either way round: normal pushes with the bridge forward, reversed
  with it in reverse. `drive_settings.cpp` keeps it in NVS (key
  `hdd_reversed`) and stores it before it takes effect. It is refused while any
  FDD, LSM or HDD is active, because the flash write stalls the motion task.
  Service mode ignores it and drives the raw bridge.
- **Tone** (`HDD PLAY`, 1–500 Hz, up to 60 s): one push per period, then coast.
  The arm should be too slow to fall all the way between pushes; very low notes
  may still knock.
- **A tone lands softly**, because the thud of the rubber is wanted only in
  rhythm. Pushes shrink over the last 200 ms (half of a tone shorter than
  400 ms), then the bridge brakes for 300 ms: the shorted coil slows the falling
  arm without supply current. STOP does the same from that moment. A PWR_OK
  loss and a driver fault cannot, so they may thud; ATX OFF waits for the
  landing (ATX lock).
- **Hit** (`HDD HIT`): one push, then the bridge coasts without braking and the
  rubber slams the arm into its stop. Push time per drive (`HDD PUSH`, 1–2000 ms,
  10 ms after a restart, not stored) sets the loudness; it is time, not a
  measured distance, so drives differ and a long push may reach the far stop.
  A music-player hit has a strength of 1–10 tenths of that push (MIDI
  velocity), at least 1 ms; the rest after it is as long as that push.
- **Beat** (`HDD BEAT`, 1–999 BPM, 1–999 bars of 16 steps): timed on the ESP32,
  because BLE delays would make the rhythm uneven. Steps lie on an absolute
  grid, so rounding does not drift, and late steps are skipped, not played as
  a burst. The beat ends by itself, also without a client. The page offers
  style presets (rock, boom bap, march, shifted accents) that fill the grid
  and BPM in the browser only; they use HDD 1–4, because module 2 (HDD 5–8)
  still has an intermittent ULT fault.
- Coil heat limits: the DRV8833 modules have no current limit and the coil
  resistance is not measured. A tone pushes for at most half a period and
  5 ms. After a hit the coil rests as long as it was pushed: an earlier `HDD HIT`
  is refused and an earlier beat step is skipped, so the coil is on at most
  half the time. The input ranges are wide on purpose, because the useful push
  lengths are found by testing; 2000 ms equals the service-mode bridge limit,
  so one command cannot leave a coil on for good. Nothing limits the total heat
  of a long beat or of repeated tones and hits: feel the coil during tests.
- A drive does one thing at a time: a hit or beat on a drive that plays a tone,
  and a tone on a beat drive, reply `ERR HDD BUSY`. A new beat replaces the old.
- Each coil change rewrites the actuator frame (about 0.3 ms), so independent
  tones may add up to 500 Hz (`ERR HDD LOAD` above), about 30 % of CPU1 by
  estimate. Drives started together share their edges and count once. LSM load
  is not part of this limit.
- Starts need a live bus, no service mode, no BUS TEST and no ULT fault on the
  chosen slots; `SVC ON` is refused while a drive is active. One fault stops both
  HDDs of a slot; ULT is ignored for 5 ms after a drive wakes its slot (see the
  ULT read), but not for the other drive if it was already awake. The panel STOP button stops every HDD.
- `HDD INFO` returns one list per field, because eight objects would not fit the
  512-byte reply; the backend reads it every 500 ms while a drive is active.

## Music player sequencer

`song_sequencer.cpp` (instruments layer, platform independent) plays a note
list on the ESP32 clock: each record is start, length, instrument, device,
voice (tone or HDD hit) and value (mHz, or hit strength 1–10). The backend
arranges the MIDI file (docs/decisions/music-player.md) and uploads the plan
over [FFF3](BLE-PROTOCOL.md#fff3-song-plan-upload); `player_mode.cpp` (modes
layer) decodes it with `song_plan.cpp` into a heap buffer and turns the `PLR`
commands into `instruments::song_*` calls. `PLR BEGIN` first calls
`song_unload`, which is refused while the song plays or pauses, because the
sequencer reads the notes in place.

- A plan is refused as a whole before it plays: unsorted starts, a device out of
  range, a hit on anything but HDD, a value outside the engines' limits (FDD and
  LSM 1–300 Hz, HDD 1–500 Hz, strength 1–10), a tone of 0 or over 60000 ms, or
  two notes at once on one device. A note may start exactly when the last ends.
  The sequencer reads these limits and the device counts from the engine headers
  (`fdd::max_rate_mhz`, `lsm::count`, `hdd::max_strength`, …), because a copy
  would drift and refuse notes the engine could play.
- Start: `song_play` passes the start gate as `player` and claims the ATX lock.
  Every FDD of the song homes once as one batch (`Engine::prepare_song`, the
  Laboratory preparation with its TRACK0 checks); when all are ready, `hold`
  makes them song drives and the first notes go out in the same pass. A failed
  homing parks the others and the song ends in `error`.
- FDD notes: `Engine::note` plays a holding drive or retunes a playing one
  without homing, because homing before each note would delay every note: leg,
  position and direction stay, the next pulse comes within one new period but
  never inside the DIR guard. A note has no duration in the engine; the
  sequencer ends it with `rest`. A note that starts as the last one ends
  retunes the drive instead of resting in between, so legato keeps SELECT.
- FDD SELECT is asserted only while a note sounds (and during parking), so the
  drive LED shows when it plays; after a rest a drive gets SELECT 2 ms before
  its first STEP, a lead that is not measured. A drive that rests from a high
  rate ramps up again like a Laboratory tone.
- LSM and HDD tones start with the note's length and end by themselves (an HDD
  tone fades its last 200 ms as in the Laboratory); hits use the strength. An
  engine that refuses a note (for example an HDD hit inside its rest time) is
  counted in `refused` and the song goes on; a note that has fully passed
  because of late work is counted too, never played late.
- Pause silences every note; FDD keep SELECT and their heads stay, the clock
  stops, the instruments and ATX stay claimed. Resume restarts the notes that
  were sounding for their remaining length, FDD without the select lead. PREV
  (`song_restart`) goes back to the start without parking. STOP, the panel STOP
  and the song end silence everything and park the song's FDD at TRACK0;
  bus power loss ends the song in `error`.
- A song that ends in `error` keeps the reason for `PLR INFO` until the next
  load or play: `homing` (a drive failed while homing, or the batch lease ran
  out), `hold`, `drive` (a song drive failed while playing) or `power`, with the
  first failed FDD and its engine error, read before parking because parking
  replaces the drive's error. PLAY from `error` homes and starts again.
- The song's next start or end is part of the motion task's next deadline.
  Per-note FFF2 reports, panel buttons and the OLED player area come later.

Host tests: `test_song_plan.py` (CRC-32, decoding in any chunk size, the
exact bytes of the backend encoder test, lost-write, size, checksum and format
refusals), `test_song_sequencer.py` (validation, legato, rests, pause,
resume, PREV, STOP, homing and FDD failures, refused and late notes),
`test_fdd.py` (song mode of the FDD engine with a simulated head), and
`test_instruments.py` (player ownership, the ATX lock through rests and
`song_unload` refused while the song plays).
Nothing of the player has run on hardware.

## Remote panel

`panel.cpp` drives the MCP23017 on the remote panel over I2C (GPIO25/26,
100 kHz, mainboard pull-ups only). The panel is a required part of the
assembly: firmware configures it once at startup and refuses ATX ON (FFF1
`ERR PANEL`, and the POWER button) when it did not answer, so nothing plays
without the physical STOP button. It is never probed again, because the panel
is only connected before the whole assembly is powered. INFO reports `panel`.
When the expander does not answer at startup, firmware samples the idle lines,
checks for an SDA-SCL bridge and scans the bus once. INFO reports `i2c` as
`ext` (mainboard pull-ups lifted both lines), `int` (only the internal pull-up
did, so the bus runs at 10 kHz), `low` (lines held low) or `short` (SDA and SCL
bridged, found by driving one line low and reading the other); `low` and
`short` skip the I2C setup, because nothing can answer. `panel: I2C scan` then
prints the answering addresses: 0x20 is the expander, 0x3c only the OLED, and
`none` points at the cable, the panel supply or a solder joint. Probe timeouts
do not prove that a slave holds SCL down: on the first assembled panel every
address timed out while both lines idled high, and the cause was a bad joint on
the expander, which answered after a reflow.

- Buttons are read only after the expander pulls INT (GPIO27) LOW; reading
  GPIOA clears it. A level counts when two reads 20 ms apart agree, and a
  change inside that window is read again, because its interrupt was already
  cleared and no further edge would arrive. A button held at startup is not a
  press.
- STOP runs a local STOP ALL whatever started the drives, so the physical
  STOP works without the app. Every press, STOP included, is reported as FFF2
  type 6: 1 PREV, 2 PLAY, 3 STOP, 4 NEXT, 5-7 spare GPA4-GPA6. PREV, PLAY and
  NEXT have no firmware action; the backend does not use them yet.
- GPB0 (ATX ON LED) follows the GPIO19 request; the hardware RAILS LED shows
  PWR_OK next to it. GPB1 (ESP LED) flashes for 0.1 s every 2 s whatever the
  BLE link, because it only shows that the firmware runs: the flashes stop
  when it hangs. The BLE link is on the OLED.
- The LED byte is rewritten every 0.5 s; that heartbeat write is the only
  check that the panel still answers. A failed transfer ends panel I/O and
  sets `panel` false until restart; playing and ATX continue, so the panel
  requirement applies only at startup.
- The task runs on CPU0 at low priority, away from the motion task on CPU1,
  and never touches the 595/165 bus.

### Panel OLED

`panel_display.cpp` draws the SSD1306 (0x3C, same bus) with ESP-IDF's
`esp_lcd` driver and the 5x7 font in `panel_font.h`, at 1x, 2x or 3x, rotated
180° (`esp_lcd_panel_mirror` on both axes), because the module sits upside down
in the panel socket. The
OLED is optional: without it, or after a failed transfer, only drawing stops;
its state stays inside the firmware (UART log at startup, not in INFO or
FFF2), because the backend cares only about the panel module as a whole.

- Startup splash for 2 s: the PCB silkscreen mark (`panel_logo.h`, generated
  by `firmware/tools/gen_panel_logo.py` from the same glyph path as the
  footprint), "SURRKLANK" and the firmware version.
- Status bar in the style of a late-90s phone: the Bluetooth rune when the
  app is connected, with 0-4 signal bars from the connection RSSI (-60, -70,
  -80, -90 dBm); a blinking rune with "?" while advertising; a crossed rune
  when BLE did not start. There is no USB icon, because the ESP32 sees only
  UART lines through the CP2102 and has no VBUS input to sense a computer.
- Player area placeholder ("-- brak --", stop symbol, `--:--/--:--`) until
  the MIDI player fills it. PREV, PLAY or NEXT show "Brak odtwarzacza MIDI"
  for 2 s; the panel STOP shows a large "STOP" for 2 s.
- Only the 8-pixel pages that changed are sent, at most twice per second, and
  always after a button read, because a full 1 KB frame takes about 0.1 s at
  100 kHz and would delay buttons.
- Burn-in: the whole image walks a one-pixel square (right, down, left, up)
  every 5 minutes inside a 1-pixel margin; static icons would otherwise burn
  in over hours. There is no dimming.

`test_panel_display.py` renders the real module against `esp_lcd` stubs and
can write PNG previews (`SURRKLANK_PREVIEW_DIR`). Offline tests use I2C/GPIO
stubs; the real expander, OLED, contrast, LEDs and the 2 m cable are not
verified.

## Timestamped FDD history

`laboratory_timing.h` owns a fixed 128-event ring, kept by `instruments.cpp`
under `motion::Guard`. It records changes of phase, direction and batch
with boot-relative microsecond timestamps. FFF1 provides clock queries and
cursor-based replay; the motion worker performs no replay I/O. These timestamps
are software observations, not independently measured physical transitions.
See [timing v1](BLE-PROTOCOL.md#laboratory-timing-v1) for time boundaries and limits.
