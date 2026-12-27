using System.Text.Json;
using Surrklank.Features.Application;
using Surrklank.Features.Connection;
using Surrklank.Features.Laboratory;
using Surrklank.Features.Service.DTOs;

namespace Surrklank.Features.Service;

// Service mode (docs/FIRMWARE.md#service-mode): manual FDD and DRV8833 outputs
// without Laboratory interlocks. Each command is one short reservation; inputs
// are read with SVC INFO every 500 ms while the mode is on, because 24 idle
// FFF2 notifications per second already lose frames.
public sealed class ServiceBenchService(IDeviceConnection connection, LaboratoryState laboratory,
    StateService updates, ILogger<ServiceBenchService> logger) : BackgroundService
{
    public static readonly string[] FddLines = ["DS0", "DS1", "DS2", "MOTOR", "DIR"];
    public static readonly string[] BridgeStates = ["COAST", "FWD", "REV", "BRAKE"];
    private static readonly TimeSpan PollInterval = TimeSpan.FromMilliseconds(500);
    private readonly object _sync = new();
    private ServiceSnapshotDto? _snapshot;

    // Null unless connected firmware reported service mode on.
    public ServiceSnapshotDto? Snapshot()
    {
        lock (_sync)
            return connection.Snapshot().Connected ? _snapshot : null;
    }

    public async Task SetModeAsync(bool enabled, CancellationToken cancellation)
    {
        using var operation = await connection.ReserveAsync("service_mode", cancellation);
        if (connection.Snapshot().Service is null)
            throw new InvalidOperationException("Tryb serwisowy jest niedostępny. Połącz ESP32, a jeśli jest połączony, wgraj aktualne firmware.");
        if (enabled && laboratory.HasActivity)
            throw new DeviceBusyException("laboratory");
        var reply = await operation.SendCommandAsync(enabled ? "SVC ON" : "SVC OFF", cancellation);
        connection.SetDevice(await operation.ReadInfoAsync(cancellation));
        await RefreshAsync(operation, cancellation);
        Check(reply);
    }

    public Task SetFddLineAsync(int device, string line, bool asserted, CancellationToken cancellation) =>
        SendAsync($"SVC FDD {device} {line} {(asserted ? 1 : 0)}", cancellation);

    public Task StepAsync(int device, int count, int rateHz, CancellationToken cancellation) =>
        SendAsync($"SVC STEP {device} {count} {rateHz}", cancellation);

    public Task SetEepAsync(int slot, bool enabled, CancellationToken cancellation) =>
        SendAsync($"SVC ACT {slot} EEP {(enabled ? 1 : 0)}", cancellation);

    public Task SetBridgeAsync(int slot, string side, string state, CancellationToken cancellation) =>
        SendAsync($"SVC ACT {slot} {side} {state}", cancellation);

    public Task StopOutputsAsync(CancellationToken cancellation) => SendAsync("SVC STOP", cancellation);

    // Running light on the LED boards with every actuator slot asleep (docs/WIRING.md#running-led-boards).
    public static readonly string[] LedModes = ["running", "all", "blink"];

    public Task SetLedTestAsync(bool enabled, string mode, CancellationToken cancellation) =>
        SendAsync($"SVC LEDTEST {(enabled ? Array.IndexOf(LedModes, mode) + 1 : 0)}", cancellation);

    public Task SetLedBitsAsync(int mask, CancellationToken cancellation) =>
        SendAsync($"SVC LEDSET {mask:X3}", cancellation);

    public static readonly string[] HeldLines = ["NONE", "CLK", "LATCH"];

    public Task HoldLineAsync(string line, CancellationToken cancellation) =>
        SendAsync($"SVC LINE {line}", cancellation);

    private async Task SendAsync(string command, CancellationToken cancellation)
    {
        using var operation = await connection.ReserveAsync("service_command", cancellation);
        var reply = await operation.SendCommandAsync(command, cancellation);
        await RefreshAsync(operation, cancellation);
        Check(reply);
    }

    private static void Check(string reply)
    {
        if (reply == "SVC OK")
            return;
        throw new InvalidOperationException(reply switch
        {
            "ERR SVC OFF" => "Tryb serwisowy jest wyłączony. Włącz go i spróbuj ponownie.",
            "ERR SVC BUS OFF" => "Tryb serwisowy wymaga włączonego ATX z PWR_OK. Włącz ATX i spróbuj ponownie.",
            "ERR SVC BUSY" => "Napęd pracuje albo trwa test magistrali. Zatrzymaj je i spróbuj ponownie.",
            "ERR SVC LED TEST" => "Wyjścia aktuatorów są uśpione podczas testu LED. Wyłącz test LED i spróbuj ponownie.",
            "ERR SVC INVALID" => "ESP32 odrzucił wpisane wartości. Popraw je i spróbuj ponownie.",
            _ => DeviceReply.Explain(reply)
        });
    }

    private async Task RefreshAsync(IDeviceOperation operation, CancellationToken cancellation)
    {
        var text = await operation.SendCommandAsync("SVC INFO", cancellation);
        var snapshot = JsonSerializer.Deserialize<ServiceSnapshotDto>(text, StateService.JsonOptions)
            ?? throw new InvalidOperationException("Invalid SVC INFO reply");
        bool ended;
        lock (_sync)
        {
            ended = _snapshot is { Service: true } && !snapshot.Service;
            _snapshot = snapshot.Service ? snapshot : null;
        }
        // Firmware ends the mode by itself on ATX OFF or PWR_OK loss; INFO then reports it.
        if (ended || (connection.Snapshot().Service == true && !snapshot.Service))
            connection.SetDevice(await operation.ReadInfoAsync(cancellation));
        updates.Publish();
    }

    protected override async Task ExecuteAsync(CancellationToken stopping)
    {
        using var timer = new PeriodicTimer(PollInterval);
        while (await timer.WaitForNextTickAsync(stopping))
        {
            var state = connection.Snapshot();
            bool known;
            lock (_sync)
            {
                if (!state.Connected)
                    _snapshot = null;
                known = _snapshot != null;
            }
            if (!state.Connected || (state.Service != true && !known))
                continue;
            try
            {
                using var operation = await connection.ReserveAsync("service_info", stopping);
                await RefreshAsync(operation, stopping);
            }
            catch (OperationCanceledException) when (stopping.IsCancellationRequested) { throw; }
            catch (DeviceBusyException) { }
            catch (Exception ex) { logger.LogDebug(ex, "Service input read failed"); }
        }
    }
}
