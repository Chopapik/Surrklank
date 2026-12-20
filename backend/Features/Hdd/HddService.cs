using System.Text.Json;
using Surrklank.Features.Application;
using Surrklank.Features.Connection;
using Surrklank.Features.Hdd.DTOs;

namespace Surrklank.Features.Hdd;

// HDD Laboratory (docs/FIRMWARE.md#hdd-laboratory): voice coils on actuator modules 1-2,
// separate from FDD batches. Each request is one short reservation; the ESP32 times
// tones and beats, because BLE delays would make a rhythm uneven. State is read with
// HDD INFO once per BLE session and every 500 ms while a drive is active.
public sealed class HddService(IDeviceConnection connection, StateService updates, ILogger<HddService> logger)
    : BackgroundService
{
    public const int DriveCount = 8;
    public const int StepCount = 16;
    public const double MinFrequencyHz = 1, MaxFrequencyHz = 500;
    public const int MaxDurationMs = 60000, MaxPushMs = 2000, MinToneUs = 400, MaxToneUs = 5000;
    public const int MinBpm = 1, MaxBpm = 999, MaxBars = 999;
    private static readonly TimeSpan PollInterval = TimeSpan.FromMilliseconds(500);
    private static readonly string[] ActiveStates = ["playing", "landing", "beat", "hit"];
    private readonly object _sync = new();
    private HddSnapshotDto? _snapshot;
    private int _session = -1;
    private bool _unsupported;

    // Null until the connected firmware answered HDD INFO.
    public HddSnapshotDto? Snapshot()
    {
        lock (_sync)
            return connection.Snapshot().Connected && _session == connection.Snapshot().Session ? _snapshot : null;
    }

    // The tone push is not stored on the ESP32, so the page sends it with every tone.
    public Task PlayAsync(IReadOnlyList<int> drives, double frequencyHz, int durationMs, IReadOnlyList<int>? toneUs,
        CancellationToken cancellation)
    {
        string play = $"HDD PLAY {Mask(drives)} {(uint)Math.Round(frequencyHz * 1000)} {durationMs}";
        return toneUs is null
            ? SendAsync(cancellation, play)
            : SendAsync(cancellation, "HDD TONE " + string.Join(',', toneUs), play);
    }

    public Task HitAsync(IReadOnlyList<int> drives, IReadOnlyList<int> pushMs, CancellationToken cancellation) =>
        SendAsync(cancellation, PushCommand(pushMs), $"HDD HIT {Mask(drives)}");

    public Task BeatAsync(HddBeatRequestDto beat, CancellationToken cancellation) =>
        SendAsync(cancellation, PushCommand(beat.PushMs),
            $"HDD BEAT {beat.Bpm} {beat.Bars} {string.Concat(beat.Pattern.Select(PatternHex))}");

    public Task StopAsync(int? drive, CancellationToken cancellation) =>
        SendAsync(cancellation, drive is null ? "HDD STOPALL" : $"HDD STOP {drive}");

    // Stored on the ESP32, so it survives a restart.
    public Task SetDirectionAsync(int drive, bool reversed, CancellationToken cancellation) =>
        SendAsync(cancellation, $"HDD DIR {drive} {(reversed ? "REV" : "FWD")}");

    // Stored on the ESP32, so it survives a restart.
    public Task SetArmAsync(int drive, bool free, CancellationToken cancellation) =>
        SendAsync(cancellation, $"HDD ARM {drive} {(free ? "FREE" : "RUBBER")}");

    private static int Mask(IReadOnlyList<int> drives) => drives.Aggregate(0, (bits, drive) => bits | 1 << (drive - 1));
    private static string PushCommand(IReadOnlyList<int> pushMs) => "HDD PUSH " + string.Join(',', pushMs);

    // Step 1 is the highest bit.
    private static string PatternHex(string steps) =>
        steps.Aggregate(0, (bits, step) => bits << 1 | (step == 'x' ? 1 : 0)).ToString("X4");

    private async Task SendAsync(CancellationToken cancellation, params string[] commands)
    {
        using var operation = await connection.ReserveAsync("hdd_command", cancellation);
        string reply = "HDD OK";
        foreach (string command in commands)
        {
            reply = await operation.SendCommandAsync(command, cancellation);
            if (reply != "HDD OK") break;
        }
        if (reply == "ERR COMMAND")
            throw new InvalidOperationException("Firmware does not support HDD; upload the current firmware");
        await RefreshAsync(operation, cancellation);
        if (reply != "HDD OK")
            throw new InvalidOperationException(reply switch
            {
                "ERR HDD BUS" => "HDD needs ATX ON with PWR_OK and service mode off",
                "ERR HDD BUSY" => "A chosen HDD is still playing; stop it first",
                "ERR HDD LOAD" => "Too many different HDD notes at once; their frequencies may add up to 500 Hz",
                "ERR HDD FAULT" => "A chosen slot reports a DRV8833 fault, or its actuator module does not answer",
                "ERR HDD ACTIVE" => "Stop every instrument before changing a drive setting",
                "ERR HDD STORAGE" => "The ESP32 could not save the drive setting; it is unchanged",
                "ERR HDD FREE" => "A chosen HDD has no rubber, so it plays tones only, no hits or beats",
                "ERR HDD INVALID" => "Invalid HDD command or value out of range",
                _ => reply
            });
    }

    private async Task RefreshAsync(IDeviceOperation operation, CancellationToken cancellation)
    {
        int session = connection.Snapshot().Session;
        var text = await operation.SendCommandAsync("HDD INFO", cancellation);
        HddSnapshotDto? snapshot = null;
        if (text.StartsWith('{'))
            snapshot = JsonSerializer.Deserialize<HddSnapshotDto>(text, StateService.JsonOptions)
                ?? throw new InvalidOperationException("Invalid HDD INFO reply");
        lock (_sync)
        {
            _session = session;
            _snapshot = snapshot;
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
                    (_session != state.Session || _snapshot is null || _snapshot.State.Any(ActiveStates.Contains));
            }
            if (!due)
                continue;
            try
            {
                using var operation = await connection.ReserveAsync("hdd_info", stopping);
                await RefreshAsync(operation, stopping);
            }
            catch (OperationCanceledException) when (stopping.IsCancellationRequested) { throw; }
            catch (DeviceBusyException) { }
            catch (Exception ex) { logger.LogDebug(ex, "HDD state read failed"); }
        }
    }
}
