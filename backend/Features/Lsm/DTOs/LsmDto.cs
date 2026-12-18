namespace Surrklank.Features.Lsm.DTOs;

public sealed record LsmPlayRequestDto(IReadOnlyList<int> Motors, double FrequencyHz, int DurationMs);
// Stored coil drive for every LSM tone: "wave" (one coil at a time) or "full" (both coils, twice the heat).
public sealed record LsmDriveRequestDto(string Drive);
public sealed record LsmStopRequestDto(int Motor);

// One entry of `LSM INFO`: state idle, playing, stopped or error; error none,
// fault (ULT LOW) or power_lost.
public sealed record LsmMotorDto(string State, string Error, double FrequencyHz, uint DurationMs, uint ElapsedMs, uint Steps);

// `LSM INFO` from firmware: LSM 1-4 in order (actuator module 3 M1-M4). Drive comes from
// `LSM DRIVE` ("wave" or "full"), because INFO has no room; null on firmware without it.
public sealed record LsmSnapshotDto(IReadOnlyList<LsmMotorDto> Lsm, string? Drive = null);
