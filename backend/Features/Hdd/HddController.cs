using Microsoft.AspNetCore.Mvc;
using Surrklank.Features.Connection;
using Surrklank.Features.Hdd.DTOs;
using Surrklank.Shared.Http;

namespace Surrklank.Features.Hdd;

[ApiController]
[Route("api/hdd")]
public sealed class HddController(HddService hdd) : ControllerBase
{
    [HttpPost("play")]
    public Task<IActionResult> PlayAsync(HddPlayRequestDto request, CancellationToken cancellation) =>
        ValidDrives(request.Drives) &&
        request.FrequencyHz is >= HddService.MinFrequencyHz and <= HddService.MaxFrequencyHz &&
        request.DurationMs is >= 1 and <= HddService.MaxDurationMs && ValidTone(request.ToneUs)
            ? RunAsync(() => hdd.PlayAsync(request.Drives, request.FrequencyHz, request.DurationMs, request.ToneUs,
                cancellation))
            : Invalid("Choose HDD 1-8, 1-500 Hz, 1-60000 ms and, if given, eight tone pushes of 400-5000 us");

    [HttpPost("hit")]
    public Task<IActionResult> HitAsync(HddHitRequestDto request, CancellationToken cancellation) =>
        ValidDrives(request.Drives) && ValidPush(request.PushMs)
            ? RunAsync(() => hdd.HitAsync(request.Drives, request.PushMs, cancellation))
            : Invalid("Choose HDD 1-8 and eight hit strengths of 1-2000 ms");

    [HttpPost("beat")]
    public Task<IActionResult> BeatAsync(HddBeatRequestDto request, CancellationToken cancellation)
    {
        bool valid = request.Bpm is >= HddService.MinBpm and <= HddService.MaxBpm &&
            request.Bars is >= 1 and <= HddService.MaxBars && ValidPush(request.PushMs) &&
            request.Pattern is { Count: HddService.DriveCount } &&
            request.Pattern.All(steps => steps is { Length: HddService.StepCount } && steps.All(step => step is 'x' or '.')) &&
            request.Pattern.Any(steps => steps.Contains('x'));
        return valid
            ? RunAsync(() => hdd.BeatAsync(request, cancellation))
            : Invalid("A beat needs 1-999 BPM, 1-999 bars, eight hit strengths of 1-2000 ms and eight 16-step patterns with at least one hit");
    }

    [HttpPut("direction")]
    public Task<IActionResult> SetDirectionAsync(HddDirectionRequestDto request, CancellationToken cancellation) =>
        request.Drive is < 1 or > HddService.DriveCount
            ? Invalid("Choose HDD 1-8")
            : RunAsync(() => hdd.SetDirectionAsync(request.Drive, request.Reversed, cancellation));

    [HttpPut("arm")]
    public Task<IActionResult> SetArmAsync(HddArmRequestDto request, CancellationToken cancellation) =>
        request.Drive is < 1 or > HddService.DriveCount
            ? Invalid("Choose HDD 1-8")
            : RunAsync(() => hdd.SetArmAsync(request.Drive, request.Free, cancellation));

    [HttpPost("stop")]
    public Task<IActionResult> StopAsync(HddStopRequestDto request, CancellationToken cancellation) =>
        request.Drive is < 1 or > HddService.DriveCount
            ? Invalid("Choose HDD 1-8")
            : RunAsync(() => hdd.StopAsync(request.Drive, cancellation));

    [HttpPost("stop/all")]
    public Task<IActionResult> StopAllAsync(CancellationToken cancellation) =>
        RunAsync(() => hdd.StopAsync(null, cancellation));

    private static bool ValidDrives(IReadOnlyList<int>? drives) => drives is { Count: > 0 } &&
        drives.All(drive => drive is >= 1 and <= HddService.DriveCount) && drives.Distinct().Count() == drives.Count;

    private static bool ValidPush(IReadOnlyList<int>? pushMs) =>
        pushMs is { Count: HddService.DriveCount } && pushMs.All(ms => ms is >= 1 and <= HddService.MaxPushMs);

    private static bool ValidTone(IReadOnlyList<int>? toneUs) => toneUs is null ||
        toneUs.Count == HddService.DriveCount && toneUs.All(us => us is >= HddService.MinToneUs and <= HddService.MaxToneUs);

    private Task<IActionResult> Invalid(string message) => Task.FromResult<IActionResult>(BadRequest(new { message }));

    private async Task<IActionResult> RunAsync(Func<Task> action)
    {
        if (!LocalOrigin.IsAllowed(Request)) return StatusCode(403, new { message = "Local origin required" });
        try
        {
            await action();
            return Ok(hdd.Snapshot());
        }
        catch (DeviceBusyException ex) { return Conflict(new { message = ex.Message, operation = ex.Operation }); }
        catch (InvalidOperationException ex) { return Conflict(new { message = ex.Message }); }
        catch (Exception ex) when (ex is not OperationCanceledException) { return StatusCode(503, new { message = "HDD outcome unknown: " + ex.Message }); }
    }
}
