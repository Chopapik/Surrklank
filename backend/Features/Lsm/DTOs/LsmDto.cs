namespace Surrklank.Features.Lsm.DTOs;

// Drive "wave" (default, one coil at a time) or "full" (both coils, a listening
// experiment with twice the coil heat).
public sealed record LsmPlayRequestDto(IReadOnlyList<int> Motors, double FrequencyHz, int DurationMs, string? Drive = null);
public sealed record LsmStopRequestDto(int Motor);

// One entry of `LSM INFO`: state idle, playing, stopped or error; error none,
// fault (ULT LOW) or power_lost.
public sealed record LsmMotorDto(string State, string Error, double FrequencyHz, uint DurationMs, uint ElapsedMs, uint Steps);

// `LSM INFO` from firmware: LSM 1-4 in order (actuator module 3 M1-M4).
public sealed record LsmSnapshotDto(IReadOnlyList<LsmMotorDto> Lsm);
