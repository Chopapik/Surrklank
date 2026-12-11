# Surrklank

Surrklank is a local application for an ESP32 device. ASP.NET Core serves the
React interface and communicates with the ESP32 over BLE. The firmware currently
supports connection, ATX control, an FDD Laboratory for up to 12 drives (three FDD modules), an LSM Laboratory
for four optical-drive steppers and USB/BLE
firmware maintenance. The mainboard, the remote panel, two FDD modules and one
actuator module (LSM 1–4) work on the bench; see the
[bring-up state](docs/FIRMWARE.md#bring-up-chain-test) and
[firmware limits](docs/FIRMWARE.md#fdd-laboratory).

The wiring reference uses **LSM (Lead-Screw Motor)** for the removed optical-drive
stepper motors, alongside FDD and HDD. HDD playback remains unimplemented; see
[instrument names](docs/WIRING.md#instrument-names).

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

The ESP32 advertises the compatibility name `EM-MIDI-IDF`. The application scans
and connects automatically, including after link loss. **Disconnect** pauses
automatic connection until **Connect** is selected. **Ping** is manual; there is
no heartbeat. Browser connection and firmware status arrive over `/ws`.

The ATX switch requests an explicit ON or OFF state. GPIO19 drives the transistor
and the physical GPIO13 button can also change the request. The displayed state
comes from the ESP32's driven output, not from browser storage or a measured
power rail. An unknown state disables the switch. See [wiring](docs/WIRING.md).
ATX ON needs the remote panel connected when the ESP32 starts; otherwise the
app shows that the panel is not connected or not responding. The panel's STOP
button stops every drive even without the app.
The ATX section also shows PWR_OK, the supply's own rail-good signal, and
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
[FIRMWARE.md](docs/FIRMWARE.md#service-mode).

The FDD Laboratory selects one or several drives, frequency and playing time.
A batch starts only after every selected drive passes its TRACK0 check.
At 200 Hz and above, the high-rate firmware profile ramps once at tone start
and allows a longer direction-change pause. The mean step rate over the whole
tone is lower than the setting. See the [motion profile](docs/FIRMWARE.md#fdd-laboratory)
when interpreting measurements.
Separate batches can overlap; **Stop FDD** stops one drive and **Stop all**
stops all drives, including preparation. Both finish by parking at TRACK0.
When duration expires, the head stays in place (`stopped`). The next start homes
and checks it before playing again. Live states and telemetry arrive over the
same `/ws`. Stop and wait for parking
before switching ATX off or uploading firmware. The physical ATX button is
ignored while Laboratory owns the drives.

**Laboratorium LSM** starts the chosen LSM 1–4 (actuator module 3, M1–M4;
see the [chain map](docs/WIRING.md#actuator-chain-map))
together at one frequency (1–300 Hz) for 1–60000 ms, separately from FDD. The
shafts turn one way; there is no homing. A DRV8833 fault or a missing actuator
module refuses the start. See [LSM Laboratory](docs/FIRMWARE.md#lsm-laboratory).

Timing-capable firmware also retains a bounded FDD event history with ESP32
monotonic timestamps. Integrations can query clock correspondence and replay
history through the [timing API](docs/BLE-PROTOCOL.md#laboratory-timing-v1).
Timestamp precision is not independently validated synchronization accuracy.

## Firmware maintenance

Isolate the ESP32 before an upload: USB only, with ATX and register/instrument
wiring disconnected. The interface asks for this confirmation. USB provisioning
requires selecting the connected CP2102 port; BLE OTA transfers only the
application image. The application builds from the current `firmware/` sources.
Neither mode changes eFuses or flash security settings.

Maintenance blocks conflicting device controls. An upload request returns HTTP
202 when the job starts; completion or failure is reported over `/ws`. A busy
device returns HTTP 409 with a reason. If the flash outcome cannot be confirmed,
the job is `uncertain` and does not resend the image automatically. Closing the
browser does not cancel an upload. See [firmware operation](docs/FIRMWARE.md).

## Interfaces and checks

| Interface | Purpose |
| --- | --- |
| `GET /` | React interface |
| `GET /api/connection` | Current connection and firmware snapshot |
| `GET /api/connection/events?limit=10` | Recent connection events |
| `PUT /api/atx` | Explicit `{"state":"on"}` or `{"state":"off"}` request |
| `POST /api/laboratory/play` | Prepare and start a `devices` batch |
| `POST /api/laboratory/stop` | Stop and park one FDD |
| `POST /api/laboratory/stop/all` | Stop and park all FDDs |
| `GET /api/firmware/ports` | Available CP2102 ports |
| `POST /api/firmware/usb`, `POST /api/firmware/ota` | Start a firmware job |
| `WS /ws` | `state` / `laboratory` snapshots and connection actions |

Firmware requests require `{"isolatedHardwareConfirmed":true}`; USB also needs
`"port":"<selected CP2102 port>"`. Local-origin checks apply to mutating HTTP
requests and browser WebSockets. See [application architecture](docs/ARCHITECTURE.md)
and [BLE application protocol](docs/BLE-PROTOCOL.md) for the state flow.

Offline checks:

```sh
dotnet build backend/Surrklank.csproj
npm --prefix frontend run build
npm --prefix frontend test
python3 backend/checks/test_device_state.py
python3 firmware/tests/test_atx_power.py
python3 firmware/tests/test_fdd.py
pio run -d firmware -e esp32
```

The backend check compiles the production state decoder in a temporary .NET
harness; the ATX check compiles the production C++ module with GPIO/FreeRTOS
stubs. The FDD check exercises the production scheduling engine with simulated
TRACK0 and movement, including unequal outward/return movement. These checks
and builds do not exercise a physical ESP32. No C# test
suite for the orchestration layer is included.
