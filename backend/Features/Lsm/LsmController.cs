using Microsoft.AspNetCore.Mvc;
using Surrklank.Features.Connection;
using Surrklank.Features.Lsm.DTOs;
using Surrklank.Shared.Http;

namespace Surrklank.Features.Lsm;

[ApiController]
[Route("api/lsm")]
public sealed class LsmController(LsmService lsm) : ControllerBase
{
    [HttpPost("play")]
    public Task<IActionResult> PlayAsync(LsmPlayRequestDto request, CancellationToken cancellation)
    {
        bool valid = request.Motors is { Count: > 0 } &&
            request.Motors.All(m => m is >= 1 and <= LsmService.MotorCount) &&
            request.Motors.Distinct().Count() == request.Motors.Count &&
            request.FrequencyHz is >= 1 and <= LsmService.MaxFrequencyHz &&
            request.DurationMs is >= 1 and <= LsmService.MaxDurationMs &&
            request.Drive is null or "wave" or "full";
        return valid
            ? RunAsync(() => lsm.PlayAsync(request.Motors, request.FrequencyHz, request.DurationMs,
                request.Drive == "full", cancellation))
            : Task.FromResult<IActionResult>(BadRequest(new { message = "Choose LSM 1-4, 1-300 Hz, 1-60000 ms and drive wave or full" }));
    }

    [HttpPost("stop")]
    public Task<IActionResult> StopAsync(LsmStopRequestDto request, CancellationToken cancellation) =>
        request.Motor is < 1 or > LsmService.MotorCount
            ? Task.FromResult<IActionResult>(BadRequest(new { message = "Choose LSM 1-4" }))
            : RunAsync(() => lsm.StopAsync(request.Motor, cancellation));

    [HttpPost("stop/all")]
    public Task<IActionResult> StopAllAsync(CancellationToken cancellation) =>
        RunAsync(() => lsm.StopAsync(null, cancellation));

    private async Task<IActionResult> RunAsync(Func<Task> action)
    {
        if (!LocalOrigin.IsAllowed(Request)) return StatusCode(403, new { message = "Local origin required" });
        try
        {
            await action();
            return Ok(lsm.Snapshot());
        }
        catch (DeviceBusyException ex) { return Conflict(new { message = ex.Message, operation = ex.Operation }); }
        catch (InvalidOperationException ex) { return Conflict(new { message = ex.Message }); }
        catch (Exception ex) when (ex is not OperationCanceledException) { return StatusCode(503, new { message = "LSM outcome unknown: " + ex.Message }); }
    }
}
