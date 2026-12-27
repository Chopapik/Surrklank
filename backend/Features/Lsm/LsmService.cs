using System.Text.Json;
using Surrklank.Features.Application;
using Surrklank.Features.Connection;
using Surrklank.Features.Lsm.DTOs;

namespace Surrklank.Features.Lsm;

// LSM Laboratory (docs/FIRMWARE.md#lsm-laboratory): optical-drive steppers on actuator
// module 3 M1-M4, separate from FDD batches. Each command is one short reservation.
// State is read with LSM INFO once per BLE session and every 500 ms while a
// motor plays, because INFO has no room left and FFF2 already drops frames.
public sealed class LsmService(IDeviceConnection connection, StateService updates, ILogger<LsmService> logger)
    : BackgroundService
{
    public const int MotorCount = 4;
    public const double MaxFrequencyHz = 300;
    public const int MaxDurationMs = 60000;
    private static readonly TimeSpan PollInterval = TimeSpan.FromMilliseconds(500);
    private readonly object _sync = new();
    private LsmSnapshotDto? _snapshot;
    private int _session = -1;
    // The drive is read once per BLE session and after a change, not with every INFO poll.
    private int _driveSession = -1;
    private string? _drive;
    private bool _unsupported;

    // Null until the connected firmware answered LSM INFO.
    public LsmSnapshotDto? Snapshot()
    {
        lock (_sync)
            return connection.Snapshot().Connected && _session == connection.Snapshot().Session ? _snapshot : null;
    }

    public Task PlayAsync(IReadOnlyList<int> motors, double frequencyHz, int durationMs, CancellationToken cancellation)
    {
        int mask = motors.Aggregate(0, (bits, motor) => bits | 1 << (motor - 1));
        return SendAsync($"LSM PLAY {mask} {(uint)Math.Round(frequencyHz * 1000)} {durationMs}", cancellation);
    }

    // Stored in firmware NVS and applied to every later tone; refused while anything moves.
    public Task SetDriveAsync(bool full, CancellationToken cancellation) =>
        SendAsync(full ? "LSM DRIVE FULL" : "LSM DRIVE WAVE", cancellation, readDrive: true);

    public Task StopAsync(int? motor, CancellationToken cancellation) =>
        SendAsync(motor is null ? "LSM STOPALL" : $"LSM STOP {motor}", cancellation);

    private async Task SendAsync(string command, CancellationToken cancellation, bool readDrive = false)
    {
        using var operation = await connection.ReserveAsync("lsm_command", cancellation);
        var reply = await operation.SendCommandAsync(command, cancellation);
        if (reply == "ERR COMMAND")
            throw new InvalidOperationException("To firmware nie obsługuje LSM. Wgraj aktualne firmware w widoku Serwis.");
        if (readDrive)
            lock (_sync)
                _driveSession = -1;
        await RefreshAsync(operation, cancellation);
        if (reply != "LSM OK")
            throw new InvalidOperationException(reply switch
            {
                "ERR LSM BUSY" => "LSM wymagają włączonego ATX z PWR_OK i wyłączonego trybu serwisowego. Sprawdź to i spróbuj ponownie.",
                "ERR LSM FAULT" => "Sterownik DRV8833 zgłasza błąd albo moduł aktuatorów nie odpowiada. Sprawdź stan modułów w widoku Serwis.",
                "ERR LSM INVALID" => "ESP32 odrzucił wpisane wartości. Popraw je i spróbuj ponownie.",
                "ERR LSM ACTIVE" => "Sterowanie cewkami zmienisz, gdy nic nie gra. Zatrzymaj FDD, LSM i HDD i spróbuj ponownie.",
                "ERR LSM STORAGE" => "ESP32 nie zapisał sterowania cewkami. Wybierz je jeszcze raz.",
                _ => DeviceReply.Explain(reply)
            });
    }

    private async Task RefreshAsync(IDeviceOperation operation, CancellationToken cancellation)
    {
        int session = connection.Snapshot().Session;
        var text = await operation.SendCommandAsync("LSM INFO", cancellation);
        LsmSnapshotDto? snapshot = null;
        if (text.StartsWith('{'))
            snapshot = JsonSerializer.Deserialize<LsmSnapshotDto>(text, StateService.JsonOptions)
                ?? throw new InvalidOperationException("Invalid LSM INFO reply");
        bool readDrive;
        lock (_sync)
            readDrive = snapshot is not null && _driveSession != session;
        string? drive = null;
        if (readDrive)
        {
            // Firmware without LSM DRIVE answers ERR LSM INVALID; the drive stays unknown.
            var reply = await operation.SendCommandAsync("LSM DRIVE", cancellation);
            drive = reply switch { "LSM DRIVE WAVE" => "wave", "LSM DRIVE FULL" => "full", _ => null };
        }
        lock (_sync)
        {
            if (readDrive)
            {
                _drive = drive;
                _driveSession = session;
            }
            _session = session;
            _snapshot = snapshot is null ? null : snapshot with { Drive = _drive };
            _unsupported = snapshot is null;
        }
        updates.Publish();
    }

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
                    (_session != state.Session || _snapshot is null || _snapshot.Lsm.Any(m => m.State == "playing"));
            }
            if (!due)
                continue;
            try
            {
                using var operation = await connection.ReserveAsync("lsm_info", stopping);
                await RefreshAsync(operation, stopping);
            }
            catch (OperationCanceledException) when (stopping.IsCancellationRequested) { throw; }
            catch (DeviceBusyException) { }
            catch (Exception ex) { logger.LogDebug(ex, "LSM state read failed"); }
        }
    }
}
