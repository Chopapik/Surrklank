using System.Text.Json;
using Surrklank.Features.Application;
using Surrklank.Features.Connection;
using Surrklank.Features.Player.DTOs;
using Surrklank.Features.Player.Plan;
using Surrklank.Features.Player.UseCases;

namespace Surrklank.Features.Player;

// The ESP32 side of the music player (docs/decisions/music-player.md): sends the current plan
// over FFF3 and sends PLR PLAY/PAUSE/RESTART/STOP. Each request is one reservation; the song
// plays on the ESP32 clock without one. State is read with PLR INFO once per BLE session and
// every 500 ms while the song homes or plays, because INFO has no room left; per-note FFF2
// reports come later.
public sealed class PlayerDeviceService(IDeviceConnection connection, PlayerService player, StateService updates,
    ILogger<PlayerDeviceService> logger) : BackgroundService
{
    private static readonly TimeSpan PollInterval = TimeSpan.FromMilliseconds(500);
    private readonly object _sync = new();
    private PlayerDeviceDto? _snapshot;
    private PlayerUploadDto? _uploaded;
    private int _session = -1;
    private bool _unsupported;

    // Null until the connected firmware answered PLR INFO.
    public PlayerDeviceDto? Snapshot()
    {
        lock (_sync)
            return connection.Snapshot().Connected && _session == connection.Snapshot().Session ? _snapshot : null;
    }

    public async Task UploadAsync(CancellationToken cancellation)
    {
        PlayerService.CurrentPlan current = player.PlanForUpload();
        EncodedPlan encoded = PlanEncoder.Encode(current.Plan);
        using var operation = await connection.ReserveAsync("player_upload", cancellation);
        try
        {
            await LoadSongUseCase.ExecuteAsync(operation, encoded, cancellation);
        }
        catch
        {
            // A refused upload leaves the ESP32 without a song; show that, but report the refusal.
            try { await RefreshAsync(operation, cancellation); }
            catch (Exception ex) { logger.LogDebug(ex, "Player state read after a failed upload failed"); }
            throw;
        }
        lock (_sync)
            _uploaded = new PlayerUploadDto(current.Name, current.Revision,
                new PlayerArrangerDto(current.Plan.Arranger.Variant, current.Plan.Arranger.Version),
                encoded.Count, encoded.Dropped, encoded.Clipped);
        await RefreshAsync(operation, cancellation);
    }

    public Task PlayAsync(CancellationToken cancellation) => SendAsync("PLR PLAY", cancellation);
    public Task PauseAsync(CancellationToken cancellation) => SendAsync("PLR PAUSE", cancellation);
    public Task RestartAsync(CancellationToken cancellation) => SendAsync("PLR RESTART", cancellation);
    public Task StopAsync(CancellationToken cancellation) => SendAsync("PLR STOP", cancellation);

    private async Task SendAsync(string command, CancellationToken cancellation)
    {
        using var operation = await connection.ReserveAsync("player_command", cancellation);
        string reply = await operation.SendCommandAsync(command, cancellation);
        await RefreshAsync(operation, cancellation);
        if (reply != "PLR OK")
            throw LoadSongUseCase.Refused(reply);
    }

    private async Task RefreshAsync(IDeviceOperation operation, CancellationToken cancellation)
    {
        int session = connection.Snapshot().Session;
        string text = await operation.SendCommandAsync("PLR INFO", cancellation);
        PlayerDeviceDto? snapshot = null;
        lock (_sync)
        {
            if (text.StartsWith('{'))
            {
                JsonElement info = JsonSerializer.Deserialize<JsonElement>(text);
                string state = info.GetProperty("state").GetString() ?? "empty";
                // A restarted ESP32 has no song, so what this backend sent is gone.
                if (state == "empty")
                    _uploaded = null;
                snapshot = new PlayerDeviceDto(state, Int(info, "position_ms"), Int(info, "length_ms"), Int(info, "count"),
                    Int(info, "started"), Int(info, "refused"), _uploaded,
                    Text(info, "fault"), info.TryGetProperty("fault_device", out var device) ? device.GetInt32() : null,
                    Text(info, "fault_error"));
            }
            _session = session;
            _snapshot = snapshot;
            _unsupported = snapshot is null;
        }
        updates.Publish();
    }

    private static int Int(JsonElement info, string name) => info.GetProperty(name).GetInt32();
    private static string? Text(JsonElement info, string name) =>
        info.TryGetProperty(name, out var value) ? value.GetString() : null;

    protected override async Task ExecuteAsync(CancellationToken stopping)
    {
        using var timer = new PeriodicTimer(PollInterval);
        while (await timer.WaitForNextTickAsync(stopping))
        {
            var state = connection.Snapshot();
            bool due;
            lock (_sync)
            {
                if (_session != state.Session)
                {
                    _snapshot = null;
                    _unsupported = false;
                }
                due = state.Connected && state.Subscribed && !_unsupported &&
                    (_session != state.Session || _snapshot is null || _snapshot.State is "preparing" or "playing");
            }
            if (!due)
                continue;
            try
            {
                using var operation = await connection.ReserveAsync("player_info", stopping);
                await RefreshAsync(operation, stopping);
            }
            catch (OperationCanceledException) when (stopping.IsCancellationRequested) { throw; }
            catch (DeviceBusyException) { }
            catch (Exception ex) { logger.LogDebug(ex, "Player state read failed"); }
        }
    }
}
