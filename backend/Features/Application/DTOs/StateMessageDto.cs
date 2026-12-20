using Surrklank.Features.Connection.DTOs;
using Surrklank.Features.Firmware.DTOs;
using Surrklank.Features.Hdd.DTOs;
using Surrklank.Features.Lsm.DTOs;
using Surrklank.Features.Player.DTOs;
using Surrklank.Features.Service.DTOs;

namespace Surrklank.Features.Application.DTOs;

public sealed record StateMessageDto(ConnectionDto Connection, FirmwareDto Firmware, ServiceSnapshotDto? Service,
    LsmSnapshotDto? Lsm, HddSnapshotDto? Hdd, PlayerDeviceDto? Player)
{
    public string Type => "state";
}
