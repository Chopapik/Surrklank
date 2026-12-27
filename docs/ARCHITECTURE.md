# Application architecture

Surrklank runs one ASP.NET Core backend process. `Program.cs` serves the React
build from `frontend/dist`, maps controllers and starts the BLE, firmware,
service-mode, LSM and HDD hosted services. Vite is a separate development server only; it proxies `/api`
and `/ws` to ASP.NET. The ESP32 is the BLE GATT server; ASP.NET is its client.

Backend code is grouped under `backend/Features/`: `Connection`, `Atx`,
`Drives`, `Diagnostics`, `Service`, `Lsm`, `Hdd`, `Player`, `Firmware`, `Laboratory` and
`Application`. Each feature owns its controller, service and
DTOs. `Shared/Http/LocalOrigin.cs` holds the origin check reused by HTTP and
WebSocket boundaries. The composition root remains `backend/Program.cs`.

## Request and state flow

| Boundary | Responsibility |
| --- | --- |
| REST controllers | Read snapshots, validate ATX/firmware requests and return HTTP status |
| `WebSocketController` | Accept `/ws`, send `state` snapshots and receive `connect`, `disconnect`, `ping` |
| `BleConnectionService` | Discover, own one BLE session, serialize native operations, decode device state |
| `AtxService` | Send explicit ATX commands and prepare maintenance |
| `DrivesService` | Send `FDD SELECT` for `PUT /api/drives/select` (`{"device":2,"line":"DS0"}`) |
| `DiagnosticsService` | Send `BUS TEST ON/OFF` for `POST /api/bus-test` (`{"enabled":true}`); the UI switch lives in the service section |
| `ServiceBenchService` | Service mode: `PUT /api/service` (`{"enabled":true}`), `POST /api/service/fdd`, `/step`, `/actuator/eep`, `/actuator/bridge`, `/led-test`, `/led-set`, `/line`, `/stop`; one short reservation per command; reads `SVC INFO` every 500 ms while the mode is on and publishes it as `service` in the `state` message |
| `LsmService` | LSM Laboratory: `POST /api/lsm/play` (`{"motors":[1,3],"frequency_hz":220,"duration_ms":2000}`), `/stop` (`{"motor":1}`), `/stop/all`, `PUT /api/lsm/drive` (`{"drive":"wave"}` or `"full"`); one short reservation per command; reads `LSM INFO` once per BLE session and every 500 ms while a motor plays, and `LSM DRIVE` once per session and after a change, published as `lsm` (with `drive`) in the `state` message (null on firmware without LSM) |
| `HddService` | HDD Laboratory, drums only: `POST /api/hdd/hit` (`{"drives":[1],"push_ms":[10,…]}`, eight strengths), `/beat` (`{"bpm":120,"bars":4,"pattern":["x...x...x...x...",…],"push_ms":[10,…]}`, eight 16-step strings), `/stop` (`{"drive":1}`), `/stop/all`, `PUT /api/hdd/direction` (`{"drive":1,"reversed":true}`); one short reservation per request; reads `HDD INFO` once per BLE session and every 500 ms while a drive is active, published as `hdd` in the `state` message (null on firmware without HDD) |
| `PlayerService` | Music player, the song side: `POST /api/player/song` (multipart field `file`, a MIDI file up to 1 MB) reads it with DryWetMIDI into tracks (one per channel of each track chunk, times in seconds after the tempo map) and arranges it; `PUT /api/player/mapping` (`{"overrides":[{"track":0,"devices":[["FDD 2","LSM 3"],[],["FDD 4"]]}]}`: one device list per part of the track, part 1 being the highest note of each chord and part 2 the next, drum parts kick, snare, cymbals; every device of a part plays it, `[]` leaves a part out and an empty list skips the track; a single string or `null` per part is still read, for mapping files saved before doubling) re-arranges with hand-mapped tracks and saves them to `data/player-mappings/<MIDI file name>.json` (git-ignored; no overrides deletes the file), and loading a MIDI file of the same name restores them, because the mapping is worked out by hand per song and must survive a restart or a song change. A saved track applies only while its index and name still match the file (otherwise it goes back to the arranger and is counted in `mapping_ignored`); `mapping_file` names the file in use. The player page exports the same JSON ("Eksportuj JSON", built in the browser) and imports it ("Importuj JSON": tracks matching by index and name are sent as `PUT /api/player/mapping`, which also saves them); `GET /api/player/song` returns the current one, which the page reads when it opens so that a refresh keeps the song and its applied mapping; unapplied table edits live in the page and are lost (each track with `parts`, its largest chord, 3 for drums); `GET /api/player/preview` returns the notes for the browser preview as number arrays (per track `[start s, length s, key, velocity, part]`, and the plan `[start s, length s, frequency Hz, HDD strength]`); responses name the arranger as `{"variant":"A","version":1}` and carry a `revision` raised by every song or mapping. Holds one song in memory, keeps mappings through `IPlayerMappingStore` and talks to no device |
| `PlayerDeviceService` | Music player, the ESP32 side: `POST /api/player/upload` encodes the current plan (`PlanEncoder`) and sends it with `LoadSongUseCase` (`PLR BEGIN`, [FFF3](BLE-PROTOCOL.md#fff3-song-plan-upload) writes with a `PLR INFO` check every 4 KB, `PLR END`) under one reservation; `POST /api/player/play`, `/pause`, `/restart`, `/stop` send one `PLR` command each. Reads `PLR INFO` once per BLE session and every 500 ms while the song homes or plays, published as `player` (with `uploaded`: name, revision, arranger, notes, dropped, clipped; and `fault`, `fault_device`, `fault_error` when the song ended in error, which the UI shows as a Polish sentence) in the `state` message (null on firmware without the player). The song plays on the ESP32 clock without a reservation |
| `PlanEncoder` | Plan to firmware records: times rounded to whole ms (a note's end is rounded on its own, so legato notes still meet), tones cut to 60 s, and tones shorter than 1 ms or notes that collide on one device after rounding dropped and counted, because the firmware refuses the whole plan otherwise |
| `IArranger` / `ArrangerA` | Allocation algorithm, swappable (only `Program.cs` names the concrete arranger; `PlayerService` reads the shown pitch ranges from the injected one, so the page matches the plan): song in, plan out (note list with provenance: every source note is played, octave-shifted or omitted with a reason). Each arranger is named by a variant (thesis letter A, B, C) and a version kept as separate fields, shown "A v3", because results are grouped by variant. A v3 rules: drums on HDD 1-3 as hits (an HDD plays nothing else, so a melodic track mapped to HDD is refused), the vocal track (General MIDI voice programs or a name with vocal, vox, voice, lead, choir) on LSM 1, other tracks on FDD 1-12 then LSM 2-4 then LSM 1, busiest first, device N of a track plays the N-th highest note of each chord (one device = skyline; `NoteParts` numbers the parts for the arranger and the preview), nominal ranges FDD 50-200, LSM 50-300 Hz (the firmware LSM limit). Rules and reasons: `docs/decisions/music-player.md` |
| `LaboratoryService` | Validate stop requests and exchange Laboratory commands |
| `PlayLaboratoryBatchUseCase` | Validate, prepare, await readiness and commit an FDD batch |
| `LaboratoryState` | Merge FFF2 device telemetry and FFF1 snapshots; invalidate lost state |
| `ApplicationStateService` | Combine feature snapshots for HTTP and WebSocket responses |
| `FirmwareService` | Start/stop the background job and retain the device reservation |
| `FirmwareUpdateUseCase` | Coordinate preparation, build, USB upload and image verification |
| `FirmwareJobState` | Own job snapshots, progress events and maintenance logs |
| `PlatformIoToolchain` | Enumerate CP2102 ports and execute PlatformIO builds/USB uploads |
| `StateService` | Wake browser WebSocket senders when snapshots change |

`GET /api/connection` returns an on-demand `ApplicationDto` with `connection`
and `firmware`. `/ws` sends the same state when subscribed and after changes;
the browser keeps this socket during ESP32 reboot. Firmware progress is pushed,
not polled through REST. The React connection hook stores WebSocket snapshots in
Zustand; the firmware hook receives job snapshots through React Query's cache.
Browser storage contains only a last-known connection label for startup display,
not an authoritative ATX state. A closed browser socket makes device actions
unavailable until it reconnects.

The same `/ws` also sends a separate `laboratory` envelope with `available`,
`supported` and one `devices` entry per drive of the connected firmware
(`fdd_count` from INFO: 12, or 8 for older images). One sender serializes both message types.
React validates the envelope and writes it to the Laboratory Zustand store.
HTTP acceptance never invents a playing or parked state. A closed browser
socket invalidates Laboratory state, TRACK0 and estimated position immediately.

The frontend has one main presentation component, `App.tsx`, plus section
components for LSM Laboratory, HDD Laboratory, advanced settings (LSM coil
drive) and service mode (`features/lsm/LsmSection.tsx`, `features/hdd/HddSection.tsx`,
`features/settings/AdvancedSettingsSection.tsx`, `features/service/ServiceSection.tsx`), with behavior in feature hooks and
stores and HTTP operations in each feature's `.api.ts` module.
`TopBar.tsx` stays on screen; `useView` picks one of the four views from the
address (`#granie`, `#laboratorium`, `#ustawienia`, `#serwis`). Hidden views stay
mounted, because a loaded song and unapplied table edits live in component
state. `useStopAll` calls the existing stop routes one by one, because BLE takes
one command at a time.
`useDeviceControls` coordinates availability and labels across connection, ATX
and firmware features. Shared
HTTP error decoding lives in `shared/http/readResponse.ts`. Zod schemas at the
HTTP/WebSocket boundaries validate incoming data and supply TypeScript types;
invalid socket messages do not update caches or stores. Optional fields from
older connection snapshots are normalized before entering application state.

The firmware reports ATX output, PWR_OK and flash state through FFF2
notifications. `connection` carries `pwr_ok`, `actuator_faults`,
`select_lines`, `bus_test` and `service` from `DeviceState`; all but `pwr_ok` come from
INFO, which the backend reads after its own commands and after each PWR_OK
event (actuator diagnostics change when the bus follows PWR_OK, and INFO has
no periodic poll). Select lines are stored on the ESP32; the UI shows only device
snapshots and disables the select fields while anything plays.
On connection the backend reads an initial device snapshot, subscribes and
requests a follow-up FFF1 `INFO` snapshot. `DeviceState` merges snapshots and
events by per-stream sequence. ESP32 state becomes unknown on BLE link loss.
The backend also watches the native library's cached connection state every
100 ms as a fallback for a missed disconnect callback; this is not an ATX poll.
See [BLE protocol](BLE-PROTOCOL.md) for event framing and delivery limits.

## Native-device ownership

`BleConnectionService.ReserveAsync` returns a disposable `DeviceOperation`.
It owns access to the private BLE semaphore and peripheral. Discovery, manual
WebSocket actions, ATX commands, state reconciliation and maintenance share this
reservation. Await all native calls before disposing it; overlapping calls on
one reservation are unsupported. The reason is visible as
`connection.operation`; a conflicting ATX or firmware HTTP request returns 409
with `detail` and `operation`. The UI disables controls only during
firmware maintenance and active Laboratory motion, and shows that reason. It
ignores short reservations (state refresh, ATX, SELECT, ping), because the
backend queues a request for up to 2 s; locking on them made every control blink. WebSocket publication does not need a reservation.

ATX and firmware workflows depend on `IDeviceConnection` and `IDeviceOperation`,
which expose owned operations without a native peripheral or semaphore. The
production implementation is the same singleton `BleConnectionService` used by
the hosted service. `IFirmwareToolchain` separates build/USB process execution
from the update policy. These contracts allow offline substitutes for future
workflow tests; there is no persistence repository in this application.

`FirmwareService` retains the reservation after returning HTTP 202. It runs
`FirmwareUpdateUseCase` inside the background job and releases the reservation
during cleanup. The use case releases BLE before the PlatformIO USB upload and
reconnects to verify the image. Firmware is flashed over USB only; see
[firmware maintenance](FIRMWARE.md#maintenance-and-verification).

## Laboratory batches

`POST /api/laboratory/play` accepts, for example:

```json
{"devices":[
  {"device_type":"fdd","device":1,"frequency_hz":220,"duration_ms":3000},
  {"device_type":"fdd","device":2,"frequency_hz":110,"duration_ms":5000}
]}
```

The request allows 1–`fdd_count` distinct FDDs, numbered 1–`fdd_count`, at 1–300 Hz for
1–60000 ms. ATX output must be ON and event-capable Laboratory firmware must
be connected. Only one new batch can prepare at a time. Existing independent
batches keep playing. Each short FFF1 exchange owns the native reservation;
waiting for preparation and playing do not hold it, so STOP remains possible.

The use case stages all parameters, requests preparation and waits for every
requested drive to become `ready` over FFF2. Only then does one COMMIT start
the batch. A preparation failure aborts the new batch without starting musical
pulses; preparation itself moves heads. After eight seconds without confirmed
readiness, one FFF1 snapshot refresh has a separate five-second budget. The
use case then commits or aborts; it does not continuously poll readiness.
Request cancellation also attempts abort with an independent cleanup budget.

`POST /api/laboratory/stop` accepts `{"device_type":"fdd","device":1}`;
`POST /api/laboratory/stop/all` has no body. Stopping a preparing member
cancels its whole pending batch; unrelated playing batches continue. Accepted
play/stop requests return 202. Application validation uses 400 and conflicts
use 409, with `message` and an operation reason when available. Framework
model-binding errors retain ASP.NET ProblemDetails. Backend messages that the page
can show are Polish and end with the next step, because the page prints `message` or
`detail` as it is; ESP32 `ERR` replies are translated in the feature that sends the
command, the rest by `DeviceReply`. The text is not a contract: clients use the
status code and `operation`. Errors of the timing routes, which the page does not
use, stay English. An unconfirmed command
outcome uses 503; a lost COMMIT reply is never automatically retried.

ATX OFF and firmware maintenance reject active/preparing Laboratory work.
ESP32 independently locks ATX while drives are active, including parking.
Unknown outcomes keep maintenance blocked until state synchronization resolves
them. Native BLE loss invalidates Laboratory state; reconnect subscribes and
reads one FFF1 snapshot per drive before publishing availability. Playing is
timed locally and can finish even if the browser/backend disconnects. Duration
expiry enters inactive `stopped` without parking; the next play request homes
the head before starting. Manual STOP retains explicit parking.

## HTTP and WebSocket interfaces

The main entry points; the feature table above lists the rest.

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
| `POST /api/firmware/usb` | Start a USB firmware job |
| `WS /ws` | `state` / `laboratory` snapshots and connection actions |

Firmware requests require `{"isolatedHardwareConfirmed":true}` and
`"port":"<selected CP2102 port>"`. Local-origin checks apply to mutating HTTP
requests and browser WebSockets. See [request and state flow](#request-and-state-flow) and the
[BLE application protocol](BLE-PROTOCOL.md).

## Current limits

FDD, LSM and HDD Laboratory playback are implemented. The music player reads,
arranges, uploads and plays MIDI files; it has not run on hardware, sends no
per-note reports and does not use the panel buttons yet.
HDD hits and beats sound good by ear in user tests; they are not measured. HDDs
play no tones.
Remote panel PREV/PLAY/NEXT presses arrive as FFF2 type 6 and are dropped
until a MIDI player consumes them; `AtxService` turns `ERR PANEL` into a
"panel not connected" message.
Drives on two PCB FDD modules home and play (user report, see the
[bring-up state](FIRMWARE.md#bring-up-chain-test)); electrical levels, pulse
accuracy and other drive models remain unverified.
The app has no manual firmware-cancel command. FFF2 delivery is not acknowledged by the
application, so an isolated final ATX event can remain unseen until reconnect.
The backend reconciles detected sequence gaps and explicit ATX commands with a
one-shot INFO request; it does not poll ATX periodically. Physical ATX output
voltage is not measured; PWR_OK is the supply's own rail-good signal.
Drives, Diagnostics, Service, LSM, HDD and player device failure paths (busy reservation, refused
or failed `FDD SELECT`, `SVC`, `LSM` or `HDD` commands, a beat refused after the old one stopped, refused bus test, missing INFO
fields on older firmware) have no automated C# tests; `backend/checks/` covers
only the state decoder and timing replay.

## Timing correspondence

LaboratoryService owns reserved, read-only clock and event-history exchanges.
LaboratoryController exposes `/api/laboratory/clock` and `/api/laboratory/events`.
The single WebSocket sender additionally publishes the last requested
`laboratory_timing` history envelope. Replay buffers can overwrite old events;
clients must detect gaps and restarts. Replay never substitutes for live state
or initiates motion. See [timing contract](BLE-PROTOCOL.md#laboratory-timing-v1).
