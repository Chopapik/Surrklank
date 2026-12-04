# Surrklank firmware and maintenance

## Build and dependencies

Firmware uses PlatformIO `espressif32@6.12.0` with ESP-IDF 5.5. It does not use
Arduino. Espressif's `ble_conn_mgr`, `ble_services` and `ble_ota_raw` components
are pinned to commit `5fbb2597b88f21ec41e952f81292ccd6ae569761` in
`firmware/src/idf_component.yml`. Component-manager downloads are generated
dependencies, not application source.

```sh
pio run -d firmware -e esp32
python3 firmware/tests/test_atx_power.py
python3 firmware/tests/test_fdd.py
python3 firmware/tests/test_fdd_control.py
python3 firmware/tests/test_panel.py
```

These commands build/check locally and do not connect to a physical ESP32.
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
Maintenance is rejected while Laboratory owns instruments; OTA START also
checks this firmware lock. Stop and finish parking before maintenance.

## FDD Laboratory

`fdd_engine.cpp` owns platform-independent drive state and pulse scheduling;
`fdd_control.cpp` owns the ESP-IDF task, GPIO and 595/165 transfer. One scheduler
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
hand-wired assembly on `main` is no longer supported by this firmware. DIR HIGH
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
`test_fdd_control.py`, counting only the configured delays), because 72-bit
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
LSM/HDD playback is not implemented, so every DRV8833 stays asleep (EEP LOW)
and coasting. FDD frames share CLK with the actuator branch but never pulse its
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
modules and GPIO35 for two actuator modules. ULT (D0–D3 of each actuator
module) becomes the `actuator_faults` mask in INFO; D4–D7, tied to GND, are
ignored. A missing actuator module or ribbon reads LOW through the mainboard
pull-down, so it looks like four faults; the UI shows this as an
actuator-chain diagnostic ("no response"). ULT reports over-current and
over-temperature, not an open or missing coil. Faults are only reported, not
acted on: LSM/HDD playback is not implemented and every DRV8833 stays asleep.
Whether ULT can report a fault while EEP holds the driver asleep is not
verified.

### Bring-up chain test

`BUS TEST ON` (FFF1, or `POST /api/bus-test` through the backend; there is no
UI control for this rarely used bring-up tool) needs a live bus and no active drive; `LAB BEGIN` is rejected
while it runs. The motion task then clocks a wave of eight ones and eight zeros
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
1 s with a multimeter; the actuator module is not tested.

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

`laboratory_timing.h` owns a fixed 128-event ring, accessed through the engine
mutex in `fdd_control.cpp`. It records changes of phase, direction and batch
with boot-relative microsecond timestamps. FFF1 provides clock queries and
cursor-based replay; the motion worker performs no replay I/O. These timestamps
are software observations, not independently measured physical transitions.
See [timing v1](BLE-PROTOCOL.md#laboratory-timing-v1) for time boundaries and limits.
