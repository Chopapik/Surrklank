# Getting started

How to run the Surrklank application, drive the device from it and check a
change without hardware. What the parts are and how they connect is in the
[README](../README.md) and [WIRING.md](WIRING.md).

## Run

Install the .NET 10 SDK, Node.js 24 or newer, npm and PlatformIO Core. Build the
frontend before starting ASP.NET:

```sh
npm --prefix frontend ci
npm --prefix frontend run build
python3 run.py
```

On Windows, use `py run.py`. Open <http://127.0.0.1:5173>. `run.py` launches the
C# application; ASP.NET serves `frontend/dist` in the same process. Rider can
also run `backend/Surrklank.csproj` directly. Rebuild the frontend when serving
changed UI files through ASP.NET.

For frontend development, keep ASP.NET running, start
`npm --prefix frontend run dev`, and open <http://127.0.0.1:5174>. Vite forwards
`/api` and `/ws` to ASP.NET. `frontend/dist` and `node_modules` are generated.

The backend uses SimpleSharpBLE 1.2.0. Its packaged native libraries support
Apple Silicon macOS, Windows x64/ARM64 and Linux x64/ARM64, but not Intel macOS.
macOS needs Bluetooth permission for the application or terminal running the
server; Linux needs BlueZ and D-Bus. Check the library's Business Source License
1.1 before commercial use. The first .NET restore needs NuGet access.

## Use the device

The page has four views, linked in the top bar: **Granie** (the music player),
**Laboratorium** (FDD, LSM, HDD tests), **Ustawienia** (SELECT lines, LSM
coils) and **Serwis** (connection details, firmware, service mode). The bar
stays on screen in every view, because connection, ATX, what plays and Stop
must be reachable from anywhere. **Stop wszystko** sends every stop command,
what plays first: the song, FDD, LSM, HDD and the service outputs. They go over
BLE one after another, so it is not an emergency stop: the panel's STOP button
works without the app.

The ESP32 advertises the compatibility name `EM-MIDI-IDF`. The application scans
and connects automatically, including after link loss. **Disconnect** pauses
automatic connection until **Connect** is selected. **Ping** is manual; there is
no heartbeat. Browser connection and firmware status arrive over `/ws`.

The ATX switch requests an explicit ON or OFF state. GPIO19 drives the transistor
and the physical GPIO13 button can also change the request. The displayed state
comes from the ESP32's driven output, not from browser storage or a measured
power rail. An unknown state disables the switch. It is also locked, with the
reason beside it, while a song (also a paused one), FDD, LSM or HDD plays,
because the ESP32 refuses ATX OFF then. See [wiring](WIRING.md).
ATX ON needs the remote panel connected when the ESP32 starts; otherwise the
app shows that the panel is not connected or not responding. The panel's STOP
button stops every drive even without the app.
**Serwis** also shows PWR_OK, the supply's own rail-good signal; the top bar
alerts while ATX is ON without it; the modules stay disconnected until PWR_OK
returns. It lists each actuator module as responding, not responding or
reporting a DRV8833 fault (over-current or over-temperature, not a missing
motor).

**Linie SELECT napędów** sets the select line of each FDD: DS1 for typical PC
drives, DS0 for Amiga drives. The ESP32 stores it and the fields are disabled
while anything plays.

**Tryb serwisowy** is a bring-up tool used at your own risk: after a
confirmation it lets you latch each drive's SELECT, MOTOR and DIR lines, send
1–200 STEP pulses without TRACK0 checks, wake DRV8833 slots and drive their
bridges (forward/reverse return to coast after 2 s), and watch raw TRACK0,
WRITE PROTECT and ULT inputs. The bring-up chain test (`BUS TEST`) is switched
there. A banner shows the mode; ATX OFF, PWR_OK loss, BLE disconnect and ESP32
restart end it, and Laboratory is disabled while it is on. See
[FIRMWARE.md](FIRMWARE.md#service-mode).

The FDD Laboratory selects one or several drives, frequency and playing time.
A batch starts only after every selected drive passes its TRACK0 check.
At 200 Hz and above, the high-rate firmware profile ramps once at tone start
and allows a longer direction-change pause. The mean step rate over the whole
tone is lower than the setting. See the [motion profile](FIRMWARE.md#fdd-laboratory)
when interpreting measurements.
Separate batches can overlap; **Stop FDD** stops one drive and **Stop all**
stops all drives, including preparation. Both finish by parking at TRACK0.
When duration expires, the head stays in place (`stopped`). The next start homes
and checks it before playing again. Live states and telemetry arrive over the
same `/ws`. Stop and wait for parking
before switching ATX off or uploading firmware. The physical ATX button is
ignored while Laboratory owns the drives.

**LSM** in Laboratorium starts the chosen LSM 1–4 (actuator module 3, M1–M4;
see the [chain map](WIRING.md#actuator-chain-map))
together at one frequency (1–300 Hz) for 1–60000 ms, separately from FDD. The
shafts turn one way; there is no homing. A DRV8833 fault, or an actuator branch
with no module connected, refuses the start. See [LSM Laboratory](FIRMWARE.md#lsm-laboratory).

**HDD** in Laboratorium plays hard-drive head coils, HDD 1–8 (actuator modules 1
and 2, M1–M2) as drums: a single hit per drive or a 16-step rhythm with BPM and
bars (no tones). **Siła** is the hit strength in
milliseconds (1–2000). Playing also needs ATX ON, PWR_OK and service mode off. If a hit
presses the arm into parking, change **Kierunek cewki** for that drive. See
[HDD Laboratory](FIRMWARE.md#hdd-laboratory).

Timing-capable firmware also retains a bounded FDD event history with ESP32
monotonic timestamps. Integrations can query clock correspondence and replay
history through the [timing API](BLE-PROTOCOL.md#laboratory-timing-v1).
Timestamp precision is not independently validated synchronization accuracy.

## Firmware maintenance

Isolate the ESP32 before an upload: USB only, with ATX and register/instrument
wiring disconnected. The interface asks for this confirmation. Firmware is flashed
over USB only: select the connected CP2102 port. The application builds from
the current `firmware/` sources. The upload does not change eFuses or flash
security settings.

Maintenance blocks conflicting device controls. An upload request returns HTTP
202 when the job starts; completion or failure is reported over `/ws`. A busy
device returns HTTP 409 with a reason. Closing the
browser does not cancel an upload. See [firmware operation](FIRMWARE.md).

## Offline checks

Run these after a change; they need no hardware:

```sh
dotnet build backend/Surrklank.csproj
npm --prefix frontend run build
npm --prefix frontend test
failed=; for t in backend/checks/test_*.py firmware/tests/test_*.py; do python3 "$t" || failed="$failed $t"; done; echo "failed:${failed:- none}"
pio run -d firmware -e esp32
```

Each `backend/checks/test_*.py` compiles production C# files (the FFF2 state
decoder, the timing replay service) into a temporary .NET
harness with offline substitutes; each `firmware/tests/test_*.py` compiles
production C++ modules with a host compiler and GPIO/FreeRTOS stubs (see
[FIRMWARE.md](FIRMWARE.md#build-and-dependencies)). These checks and builds do
not exercise a physical ESP32. No C# test suite for the orchestration layer is
included. For a smoke check of the running server without a device, start it
with `BLE_AUTO_SCAN=false` (no automatic BLE scan) and request `GET /` and
`GET /api/connection`.
