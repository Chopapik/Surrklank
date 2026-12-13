# Documentation map

| I want to… | Read |
| --- | --- |
| run the application and use the device | [GETTING-STARTED.md](GETTING-STARTED.md) |
| understand the software | [ARCHITECTURE.md](ARCHITECTURE.md) |
| talk to the ESP32 over BLE | [BLE-PROTOCOL.md](BLE-PROTOCOL.md) |
| build or flash firmware, or read how the Laboratory plays | [FIRMWARE.md](FIRMWARE.md) |
| wire or debug the hardware | [WIRING.md](WIRING.md) |
| understand a board, rebuild it or order it | [hardware/README.md](../hardware/README.md) |
| solder a board or build the cables | guides in [hardware/assembly/](../hardware/assembly/) (open the `.html` files in a browser) |
| see why something is the way it is | `git log`: every commit body explains its decision |

How the documents are written:

- They describe **current behaviour**. History lives in commits: every commit body
  explains the decision, so `git log --oneline` is the project timeline.
- A statement with a reason carries it in the same line ("…, because …"). Before
  changing such behaviour, read the commit that introduced it
  (`git log -S '<phrase>' -- <doc>`).
- **"User report"** or **"user observation"** with a date means something the
  builder saw on the bench, not an instrument measurement. Builds and offline
  tests are not physical-device validation.
- **"Proposed"** means designed but not built. If a board or feature is not marked
  as working, treat it as untested.
