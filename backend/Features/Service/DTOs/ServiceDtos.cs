namespace Surrklank.Features.Service.DTOs;

public sealed record ServiceModeRequestDto(bool Enabled);
public sealed record ServiceFddLineRequestDto(int Device, string Line, bool Asserted);
public sealed record ServiceStepRequestDto(int Device, int Count, int RateHz);
public sealed record ServiceEepRequestDto(int Slot, bool Enabled);
public sealed record ServiceBridgeRequestDto(int Slot, string Side, string State);
// Mode: running (one LED after another), all (every LED on) or blink (all, 1 s on, 1 s off).
public sealed record ServiceLedTestRequestDto(bool Enabled, string Mode = "running");

// Fixed LED board bits (bit 0 = HDD1 … bit 11 = LSM4) for measuring each 595 output.
public sealed record ServiceLedSetRequestDto(int Mask);

// Actuator-branch line held HIGH during the LED test: NONE, CLK or LATCH.
public sealed record ServiceLineRequestDto(string Line);

// `SVC INFO` from firmware. Asserted bits per drive follow the FDD line order
// (1 DS0, 2 DS1, 4 DS2, 8 MOTOR, 16 DIR); Track0/WriteProtect/Eep are masks with
// bit i = drive or slot i + 1 (raw active-LOW inputs read as set bits); Bridges
// holds two letters per slot (A, B): c coast, f forward, r reverse, b brake, one
// pair per actuator slot of the chain. Installed masks out reserved slots without a
// DRV8833 (-1, every slot, from older firmware). LedTest is false from firmware
// without LED boards; LedMode: 0 off, 1 running, 2 all, 3 blink, 4 fixed bits (SVC LEDSET).
public sealed record ServiceSnapshotDto(
    bool Service,
    bool Bus,
    IReadOnlyList<int> Asserted,
    IReadOnlyList<int> Steps,
    int Track0,
    int WriteProtect,
    int Eep,
    string Bridges,
    int Faults,
    bool BusTest,
    bool LedTest = false,
    int LedMode = 0,
    int Installed = -1);
