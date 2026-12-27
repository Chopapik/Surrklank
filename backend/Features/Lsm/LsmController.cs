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
            request.DurationMs is >= 1 and <= LsmService.MaxDurationMs;
        return valid
            ? RunAsync(() => lsm.PlayAsync(request.Motors, request.FrequencyHz, request.DurationMs, cancellation))
            : Task.FromResult<IActionResult>(BadRequest(new { message = "Zaznacz co najmniej jeden LSM i wpisz 1–300 Hz oraz 1–60000 ms." }));
    }

    [HttpPut("drive")]
    public Task<IActionResult> SetDriveAsync(LsmDriveRequestDto request, CancellationToken cancellation) =>
        request.Drive is "wave" or "full"
            ? RunAsync(() => lsm.SetDriveAsync(request.Drive == "full", cancellation))
            : Task.FromResult<IActionResult>(BadRequest(new { message = "Wybierz sterowanie cewkami wave albo full." }));

    [HttpPost("stop")]
    public Task<IActionResult> StopAsync(LsmStopRequestDto request, CancellationToken cancellation) =>
        request.Motor is < 1 or > LsmService.MotorCount
            ? Task.FromResult<IActionResult>(BadRequest(new { message = "Wybierz LSM 1–4." }))
            : RunAsync(() => lsm.StopAsync(request.Motor, cancellation));

    [HttpPost("stop/all")]
    public Task<IActionResult> StopAllAsync(CancellationToken cancellation) =>
        RunAsync(() => lsm.StopAsync(null, cancellation));

    private async Task<IActionResult> RunAsync(Func<Task> action)
    {
        if (!LocalOrigin.IsAllowed(Request)) return StatusCode(403, new { message = LocalOrigin.Refused });
        try
        {
            await action();
            return Ok(lsm.Snapshot());
        }
        catch (DeviceBusyException ex) { return Conflict(new { message = ex.Message, operation = ex.Operation }); }
        catch (InvalidOperationException ex) { return Conflict(new { message = ex.Message }); }
        catch (Exception ex) when (ex is not OperationCanceledException) { return StatusCode(503, new { message = "Nie wiadomo, czy LSM wykonały polecenie. Sprawdź ich stan, zanim spróbujesz ponownie. Szczegóły: " + ex.Message }); }
    }
}
