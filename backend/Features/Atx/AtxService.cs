using Surrklank.Features.Laboratory;
using System.Text.Json;
using Surrklank.Features.Connection;

namespace Surrklank.Features.Atx;

// ATX commands share the BLE gate with firmware maintenance; state arrives through FFF2.
public sealed class AtxService(IDeviceConnection connection, LaboratoryState laboratory)
{
    public async Task SetAsync(bool on, CancellationToken cancellation)
    {
        using var operation = await connection.ReserveAsync("atx", cancellation);
        if (!on && laboratory.HasActivity)
            throw new DeviceBusyException("laboratory");
        if (connection.Snapshot().AtxOn is null)
            throw new InvalidOperationException("Stan ATX jest nieznany. Połącz ESP32, a jeśli jest połączony, wgraj aktualne firmware w widoku Serwis.");
        string command = on ? "ATX ON" : "ATX OFF";
        var reply = await operation.SendCommandAsync(command, cancellation);
        // A one-shot read reconciles a missed command-result event without periodic polling.
        connection.SetDevice(await operation.ReadInfoAsync(cancellation));
        if (reply == "ERR PANEL")
            throw new InvalidOperationException("ATX pozostał wyłączony, bo ESP32 nie wykrył panelu przy starcie. Podłącz panel, uruchom ESP32 ponownie i włącz ATX.");
        if (reply != command)
            throw new InvalidOperationException((reply, on) switch
            {
                ("ERR MAINTENANCE", false) => "ESP32 nie wyłączył ATX, bo instrumenty pracują. Zatrzymaj je i spróbuj ponownie.",
                ("ERR MAINTENANCE", true) => "ESP32 nie włączył ATX, bo jest przygotowany do aktualizacji firmware. Dokończ ją albo uruchom ESP32 ponownie.",
                _ => DeviceReply.Explain(reply),
            });
    }

    // Caller holds the BLE gate. Older firmware has no ATX control; isolation confirmation
    // remains mandatory for its first update. Never send an unsupported command to it.
    public async Task PrepareWhileLockedAsync(IDeviceOperation operation, CancellationToken cancellation)
    {
        if (laboratory.HasActivity)
            throw new DeviceBusyException("laboratory");
        var snapshot = connection.Snapshot();
        if (!snapshot.Connected || snapshot.AtxOn is null)
            return;
        if (await operation.SendCommandAsync("ATX PREPARE", cancellation) != "ATX OFF")
            throw new InvalidOperationException("ESP32 nie pozwolił na aktualizację, bo instrumenty pracują. Zatrzymaj je i spróbuj ponownie.");
        var info = await operation.ReadInfoAsync(cancellation);
        connection.SetDevice(info);
        if (!info.TryGetProperty("atx_on", out var on) || on.ValueKind != JsonValueKind.False)
            throw new InvalidOperationException("ESP32 nie potwierdził wyłączenia ATX. Wyłącz ATX u góry strony i spróbuj ponownie.");
    }

}
