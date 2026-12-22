using Surrklank.Features.Application.DTOs;
using Surrklank.Features.Connection;
using Surrklank.Features.Firmware;
using Surrklank.Features.Hdd;
using Surrklank.Features.Lsm;
using Surrklank.Features.Player;
using Surrklank.Features.Service;

namespace Surrklank.Features.Application;

public sealed class ApplicationStateService(IDeviceConnection connection, FirmwareService firmware, ServiceBenchService service,
    LsmService lsm, HddService hdd, PlayerDeviceService player)
{
    public ApplicationDto Snapshot() => new(connection.Snapshot(), firmware.Snapshot());

    public StateMessageDto Message() =>
        new(connection.Snapshot(), firmware.Snapshot(), service.Snapshot(), lsm.Snapshot(), hdd.Snapshot(), player.Snapshot());
}
