using Surrklank.Features.Connection.DTOs;
using Surrklank.Features.Firmware.DTOs;
using Surrklank.Features.Lsm.DTOs;
using Surrklank.Features.Service.DTOs;

namespace Surrklank.Features.Application.DTOs;

public sealed record StateMessageDto(ConnectionDto Connection, FirmwareDto Firmware, ServiceSnapshotDto? Service,
    LsmSnapshotDto? Lsm)
{
    public string Type => "state";
}
