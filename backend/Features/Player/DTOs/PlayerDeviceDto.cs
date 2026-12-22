namespace Surrklank.Features.Player.DTOs;

// The song on the ESP32 from PLR INFO, published as `player` in the WebSocket state.
// State: empty, loaded, preparing (FDD homing), playing, paused, done, error.
// Started/Refused: notes begun since PLAY and notes an engine did not accept.
// Fault: why the song ended in error (homing, hold, drive, power; none otherwise), FaultDevice
// the FDD that failed (0 = none) and FaultError its engine error (track0_missing, timing, ...);
// all three null on firmware that does not report them.
public sealed record PlayerDeviceDto(string State, int PositionMs, int LengthMs, int Count, int Started, int Refused,
    PlayerUploadDto? Uploaded, string? Fault, int? FaultDevice, string? FaultError);

// What this backend sent: Revision matches PlayerSongDto.Revision while the plan in the
// table is the one on the ESP32. Dropped/Clipped: see EncodedPlan.
public sealed record PlayerUploadDto(string Name, int Revision, PlayerArrangerDto Arranger, int Notes, int Dropped,
    int Clipped);
