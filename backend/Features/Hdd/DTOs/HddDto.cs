namespace Surrklank.Features.Hdd.DTOs;

// ToneUs: optional longest tone push of HDD 1-8 in microseconds; sent before the tone.
public sealed record HddPlayRequestDto(IReadOnlyList<int> Drives, double FrequencyHz, int DurationMs,
    IReadOnlyList<int>? ToneUs = null);

// PushMs: hit strength of HDD 1-8 in milliseconds of coil time.
public sealed record HddHitRequestDto(IReadOnlyList<int> Drives, IReadOnlyList<int> PushMs);

// Pattern: one string of 16 characters per HDD 1-8, "x" hit and "." rest.
public sealed record HddBeatRequestDto(int Bpm, int Bars, IReadOnlyList<string> Pattern, IReadOnlyList<int> PushMs);
public sealed record HddStopRequestDto(int Drive);

// Reversed: the coil is wired the other way round, so a push drives its bridge in reverse.
public sealed record HddDirectionRequestDto(int Drive, bool Reversed);

// Free: the drive has no rubber band, so its tone pushes and pulls and it takes no hits.
public sealed record HddArmRequestDto(int Drive, bool Free);

public sealed record HddBeatDto(bool Active, int Bpm, int Bars, int Step);

// `HDD INFO` from firmware: one entry per HDD 1-8 in every list. State is idle,
// playing, landing, beat, hit, stopped, fault (ULT LOW) or power_lost. Reversed and
// Free are bit masks, bit 0 = HDD 1; firmware without free arms omits Free (0).
public sealed record HddSnapshotDto(IReadOnlyList<string> State, IReadOnlyList<double> FrequencyHz,
    IReadOnlyList<uint> DurationMs, IReadOnlyList<uint> ElapsedMs, IReadOnlyList<int> PushMs, int Reversed,
    HddBeatDto Beat, int Free = 0);
