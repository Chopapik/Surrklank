using Microsoft.AspNetCore.Mvc;
using Surrklank.Features.Connection;
using Surrklank.Features.Laboratory;
using Surrklank.Features.Service.DTOs;
using Surrklank.Shared.Http;

namespace Surrklank.Features.Service;

[ApiController]
[Route("api/service")]
public sealed class ServiceController(ServiceBenchService service) : ControllerBase
{
    [HttpPut]
    public Task<IActionResult> SetModeAsync(ServiceModeRequestDto request, CancellationToken cancellation) =>
        RunAsync(() => service.SetModeAsync(request.Enabled, cancellation));

    [HttpPost("fdd")]
    public Task<IActionResult> SetFddLineAsync(ServiceFddLineRequestDto request, CancellationToken cancellation) =>
        request.Device is < 1 or > LaboratoryState.MaxDeviceCount || !ServiceBenchService.FddLines.Contains(request.Line)
            ? Task.FromResult<IActionResult>(BadRequest(new { message = "Device must be 1-12 and line DS0, DS1, DS2, MOTOR or DIR" }))
            : RunAsync(() => service.SetFddLineAsync(request.Device, request.Line, request.Asserted, cancellation));

    [HttpPost("step")]
    public Task<IActionResult> StepAsync(ServiceStepRequestDto request, CancellationToken cancellation) =>
        request.Device is < 1 or > LaboratoryState.MaxDeviceCount || request.Count is < 1 or > 200 || request.RateHz is < 1 or > 300
            ? Task.FromResult<IActionResult>(BadRequest(new { message = "Device 1-12, 1-200 steps, 1-300 Hz" }))
            : RunAsync(() => service.StepAsync(request.Device, request.Count, request.RateHz, cancellation));

    [HttpPost("actuator/eep")]
    public Task<IActionResult> SetEepAsync(ServiceEepRequestDto request, CancellationToken cancellation) =>
        request.Slot is < 1 or > 12
            ? Task.FromResult<IActionResult>(BadRequest(new { message = "Slot must be 1-12" }))
            : RunAsync(() => service.SetEepAsync(request.Slot, request.Enabled, cancellation));

    [HttpPost("actuator/bridge")]
    public Task<IActionResult> SetBridgeAsync(ServiceBridgeRequestDto request, CancellationToken cancellation) =>
        request.Slot is < 1 or > 12 || request.Side is not ("A" or "B") || !ServiceBenchService.BridgeStates.Contains(request.State)
            ? Task.FromResult<IActionResult>(BadRequest(new { message = "Slot 1-12, side A or B, state COAST, FWD, REV or BRAKE" }))
            : RunAsync(() => service.SetBridgeAsync(request.Slot, request.Side, request.State, cancellation));

    [HttpPost("led-test")]
    public Task<IActionResult> SetLedTestAsync(ServiceLedTestRequestDto request, CancellationToken cancellation) =>
        !ServiceBenchService.LedModes.Contains(request.Mode)
            ? Task.FromResult<IActionResult>(BadRequest(new { message = "Mode must be running, all or blink" }))
            : RunAsync(() => service.SetLedTestAsync(request.Enabled, request.Mode, cancellation));

    [HttpPost("led-set")]
    public Task<IActionResult> SetLedBitsAsync(ServiceLedSetRequestDto request, CancellationToken cancellation) =>
        request.Mask is < 0 or > 0xFFF
            ? Task.FromResult<IActionResult>(BadRequest(new { message = "Mask must be 0-4095 (bit 0 = HDD1, bit 11 = LSM4)" }))
            : RunAsync(() => service.SetLedBitsAsync(request.Mask, cancellation));

    [HttpPost("line")]
    public Task<IActionResult> HoldLineAsync(ServiceLineRequestDto request, CancellationToken cancellation) =>
        !ServiceBenchService.HeldLines.Contains(request.Line)
            ? Task.FromResult<IActionResult>(BadRequest(new { message = "Line must be NONE, CLK or LATCH" }))
            : RunAsync(() => service.HoldLineAsync(request.Line, cancellation));

    [HttpPost("stop")]
    public Task<IActionResult> StopAsync(CancellationToken cancellation) =>
        RunAsync(() => service.StopOutputsAsync(cancellation));

    private async Task<IActionResult> RunAsync(Func<Task> action)
    {
        if (!LocalOrigin.IsAllowed(Request)) return StatusCode(403, new { message = "Local origin required" });
        try
        {
            await action();
            return Ok(service.Snapshot());
        }
        catch (DeviceBusyException ex) { return Conflict(new { message = ex.Message, operation = ex.Operation }); }
        catch (InvalidOperationException ex) { return Conflict(new { message = ex.Message }); }
    }
}
