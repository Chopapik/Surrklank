using Surrklank.Features.Connection;
using Surrklank.Features.Laboratory;

namespace Surrklank.Features.Diagnostics;

// Bring-up tools for the PCB modules; actuator-chain state arrives in INFO.
public sealed class DiagnosticsService(IDeviceConnection connection, LaboratoryState laboratory)
{
    public async Task SetBusTestAsync(bool enabled, CancellationToken cancellation)
    {
        using var operation = await connection.ReserveAsync("bus_test", cancellation);
        if (enabled && laboratory.HasActivity)
            throw new DeviceBusyException("laboratory");
        if (connection.Snapshot().BusTest is null)
            throw new InvalidOperationException("Test magistrali jest niedostępny. Połącz ESP32, a jeśli jest połączony, wgraj aktualne firmware.");
        string command = enabled ? "BUS TEST ON" : "BUS TEST OFF";
        var reply = await operation.SendCommandAsync(command, cancellation);
        connection.SetDevice(await operation.ReadInfoAsync(cancellation));
        if (reply != command)
            throw new InvalidOperationException(reply == "ERR BUS BUSY"
                ? "Test magistrali wymaga trybu serwisowego, włączonego ATX z PWR_OK i zatrzymanych napędów. Sprawdź to i spróbuj ponownie."
                : DeviceReply.Explain(reply));
    }
}
