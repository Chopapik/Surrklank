using Surrklank.Features.Laboratory;
using Surrklank.Features.Connection;
using Surrklank.Features.Firmware.DTOs;
using Surrklank.Features.Firmware.Toolchain;

namespace Surrklank.Features.Firmware;

// Owns the background job and its reservation beyond the HTTP request lifetime.
public sealed class FirmwareService(IDeviceConnection connection, FirmwareUpdateUseCase update,
    IFirmwareToolchain toolchain, FirmwareJobState job, ILogger<FirmwareService> logger, LaboratoryState laboratory) : IHostedService
{
    private readonly object _sync = new();
    private CancellationTokenSource? _cancellation;
    private Task? _task;

    public FirmwareDto Snapshot() => job.Snapshot();

    public Task<IReadOnlyList<SerialPortDto>> PortsAsync(CancellationToken cancellation = default) =>
        toolchain.ListPortsAsync(cancellation);

    public async Task StartAsync(FirmwareRequestDto request, CancellationToken requestCancellation)
    {
        if (!request.IsolatedHardwareConfirmed)
            throw new ArgumentException("Zostaw ESP32 podłączone tylko przez USB, odłącz ATX i przewody rejestrów oraz napędów, a potem to potwierdź.");

        var operation = await connection.ReserveAsync("firmware_update", requestCancellation);
        try
        {
            if (laboratory.HasActivity)
                throw new DeviceBusyException("laboratory");
            var ports = await PortsAsync(requestCancellation);
            if (string.IsNullOrWhiteSpace(request.Port) || !ports.Any(port => port.Port == request.Port))
                throw new ArgumentException("Nie wybrano portu ESP32. Podłącz ESP32 kablem USB, odśwież stronę i wybierz port.");
            lock (_sync)
            {
                job.Begin();
                _cancellation = new CancellationTokenSource();
                var token = _cancellation.Token;
                _task = Task.Run(() => RunAsync(operation, request.Port, token));
            }
        }
        catch
        {
            operation.Dispose();
            throw;
        }
    }

    private async Task RunAsync(IDeviceOperation operation, string port, CancellationToken cancellationToken)
    {
        try
        {
            await update.ExecuteAsync(operation, port, cancellationToken);
        }
        catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
        {
            job.Record("cancelled", error: "Aktualizację przerwano, a firmware może być zapisane tylko częściowo. Sprawdź stan ESP32, a potem wgraj firmware ponownie.");
            await operation.DisconnectAsync();
        }
        catch (Exception ex)
        {
            logger.LogWarning(ex, "Firmware maintenance failed");
            // Own errors already say what to do; library errors are in English.
            job.Record("failed", error: ex is InvalidOperationException or TimeoutException ? ex.Message
                : "Aktualizacja firmware nie powiodła się. Sprawdź stan ESP32, a potem spróbuj ponownie. Szczegóły: " + ex.Message);
            await operation.DisconnectAsync();
        }
        finally
        {
            lock (_sync)
            {
                _cancellation?.Dispose();
                _cancellation = null;
            }
            job.Finish();
            operation.Dispose();
        }
    }

    public Task StartAsync(CancellationToken cancellationToken) => Task.CompletedTask;

    public async Task StopAsync(CancellationToken cancellationToken)
    {
        Task? current;
        lock (_sync)
        {
            _cancellation?.Cancel();
            current = _task;
        }
        if (current != null)
            await current.WaitAsync(cancellationToken);
    }
}
