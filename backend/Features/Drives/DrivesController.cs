using Microsoft.AspNetCore.Mvc;
using Surrklank.Features.Connection;
using Surrklank.Features.Drives.DTOs;
using Surrklank.Features.Laboratory;
using Surrklank.Shared.Http;

namespace Surrklank.Features.Drives;

[ApiController]
[Route("api/drives")]
public sealed class DrivesController(DrivesService drives) : ControllerBase
{
    [HttpPut("select")]
    public async Task<IActionResult> SetSelectAsync(DriveSelectRequestDto request, CancellationToken cancellation)
    {
        if (!LocalOrigin.IsAllowed(Request)) return StatusCode(403, new { message = LocalOrigin.Refused });
        if (request.Device is < 1 or > LaboratoryState.MaxDeviceCount || !DrivesService.Lines.Contains(request.Line))
            return BadRequest(new { message = "Wybierz FDD 1–12 i linię DS0, DS1 albo DS2." });
        try
        {
            await drives.SetSelectAsync(request.Device, request.Line, cancellation);
            return Ok(new { device = request.Device, line = request.Line });
        }
        catch (DeviceBusyException ex) { return Conflict(new { message = ex.Message, operation = ex.Operation }); }
        catch (InvalidOperationException ex) { return Conflict(new { message = ex.Message }); }
    }
}
