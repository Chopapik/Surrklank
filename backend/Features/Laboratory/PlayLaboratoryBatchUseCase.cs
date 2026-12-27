using System.Security.Cryptography;
using Surrklank.Features.Application;
using Surrklank.Features.Connection;
using Surrklank.Features.Laboratory.DTOs;

namespace Surrklank.Features.Laboratory;

public sealed class PlayLaboratoryBatchUseCase(IDeviceConnection connection, LaboratoryState state, StateService updates)
{
    private readonly SemaphoreSlim _preparation = new(1, 1);
    public async Task<uint> ExecuteAsync(LaboratoryPlayRequestDto request, CancellationToken cancellationToken)
    {
        int drives = state.DeviceCount;
        if (request.Devices == null || request.Devices.Count < 1 || request.Devices.Count > drives)
            throw new ArgumentException($"Zaznacz od 1 do {drives} napędów FDD.");
        if (request.Devices.Any(d => d == null || d.DeviceType != "fdd" || d.Device < 1 || d.Device > drives || !double.IsFinite(d.FrequencyHz) || d.FrequencyHz is < 1 or > 300 || d.DurationMs is < 1 or > 60000))
            throw new ArgumentException($"Wybierz FDD 1–{drives} i wpisz 1–300 Hz oraz 1–60000 ms.");
        if (request.Devices.Select(d => d.Device).Distinct().Count() != request.Devices.Count)
            throw new ArgumentException("Ten sam FDD jest wybrany dwa razy. Zostaw go raz.");
        if (!await _preparation.WaitAsync(0, cancellationToken)) throw new DeviceBusyException("laboratory_preparation");
        uint batch = (uint)RandomNumberGenerator.GetInt32(1, int.MaxValue);
        bool began = false, commitAttempted = false;
        var listener = updates.Subscribe();
        try
        {
            using (var operation = await connection.ReserveAsync("laboratory_prepare", cancellationToken))
            {
                LaboratoryService.RequireReady(connection, state);
                if (connection.Snapshot().AtxOn != true) throw new InvalidOperationException("ATX jest wyłączony. Włącz go u góry strony i uruchom FDD ponownie.");
                if (request.Devices.Any(d => LaboratoryState.IsActive(state.Snapshot().Devices[d.Device - 1].State)))
                    throw new DeviceBusyException("laboratory_device");
                state.SetPreparing(true);
                int mask = request.Devices.Sum(d => 1 << (d.Device - 1));
                began = true;
                await LaboratoryService.SendAsync(operation, $"LAB BEGIN {batch} {mask}", cancellationToken);
                foreach (var device in request.Devices)
                    await LaboratoryService.SendAsync(operation, FormattableString.Invariant($"LAB SET {batch} {device.Device} {(uint)Math.Round(device.FrequencyHz * 1000)} {device.DurationMs}"), cancellationToken);
                await LaboratoryService.SendAsync(operation, $"LAB PREPARE {batch}", cancellationToken);
            }
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            timeout.CancelAfter(TimeSpan.FromSeconds(8));
            try
            {
                while (!Ready(batch, request)) await listener.Reader.ReadAsync(timeout.Token);
            }
            catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
            {
                using var refresh = new CancellationTokenSource(TimeSpan.FromSeconds(5));
                using var operation = await connection.ReserveAsync("laboratory_refresh", refresh.Token);
                await operation.RefreshLaboratoryAsync(refresh.Token);
                if (!Ready(batch, request)) throw new InvalidOperationException("FDD nie przygotowały się na czas. Sprawdź kolumnę Stan przy każdym FDD i spróbuj ponownie.");
            }
            using (var operation = await connection.ReserveAsync("laboratory_start", cancellationToken))
            {
                LaboratoryService.RequireReady(connection, state);
                if (!Ready(batch, request)) throw new InvalidOperationException("FDD nie są już gotowe do startu. Uruchom je ponownie.");
                commitAttempted = true;
                await LaboratoryService.SendAsync(operation, $"LAB COMMIT {batch}", cancellationToken);
                await operation.RefreshLaboratoryAsync(cancellationToken);
            }
            return batch;
        }
        catch (Exception ex)
        {
            if (commitAttempted && ex is not LaboratoryCommandRejectedException)
            {
                state.MarkUncertain();
                throw new LaboratoryOutcomeUnknownException("ESP32 nie potwierdził startu.", ex);
            }
            if (began)
            {
                try
                {
                    using var cleanup = new CancellationTokenSource(TimeSpan.FromSeconds(5));
                    using var operation = await connection.ReserveAsync("laboratory_abort", cleanup.Token);
                    await LaboratoryService.SendAsync(operation, $"LAB ABORT {batch}", cleanup.Token);
                    await operation.RefreshLaboratoryAsync(cleanup.Token);
                }
                catch { state.MarkUncertain(); }
            }
            throw;
        }
        finally
        {
            state.SetPreparing(false);
            updates.Unsubscribe(listener);
            _preparation.Release();
        }
    }
    private bool Ready(uint batch, LaboratoryPlayRequestDto request)
    {
        var snapshot = state.Snapshot();
        if (!snapshot.Available) throw new InvalidOperationException("Stan FDD jest nieznany. Kliknij „Rozłącz”, potem „Połącz” i spróbuj ponownie.");
        var devices = request.Devices.Select(d => snapshot.Devices[d.Device - 1]).ToArray();
        var failed = devices.OrderBy(d => d.ErrorCode == 5).FirstOrDefault(d => d.Batch == batch && d.ErrorCode != 0);
        if (failed != null) throw new InvalidOperationException($"FDD {failed.Device}: {failed.Message}.");
        if (devices.Any(d => d.Batch == batch && d.State is "parking" or "parked")) throw new InvalidOperationException("Przygotowanie FDD zostało zatrzymane. Uruchom je ponownie.");
        return devices.All(d => d.Batch == batch && d.State == "ready");
    }
}
