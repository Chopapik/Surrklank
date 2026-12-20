using Microsoft.AspNetCore.Mvc;
using Surrklank.Features.Player.Arrangers;
using Surrklank.Features.Player.DTOs;
using Surrklank.Features.Player.Plan;
using Surrklank.Shared.Http;

namespace Surrklank.Features.Player;

[ApiController]
[Route("api/player")]
public sealed class PlayerController(PlayerService player) : ControllerBase
{
    private const long MaxMidiBytes = 1024 * 1024;

    [HttpGet("song")]
    public IActionResult Current() =>
        player.Current() is { } song ? Ok(song) : NotFound(new { message = "No MIDI file loaded" });

    // Multipart form with one field "file".
    [HttpPost("song")]
    [RequestSizeLimit(MaxMidiBytes + 64 * 1024)]
    public IActionResult Load(IFormFile? file)
    {
        if (!LocalOrigin.IsAllowed(Request)) return StatusCode(403, new { message = "Local origin required" });
        if (file is null || file.Length == 0) return BadRequest(new { message = "Choose a MIDI file" });
        if (file.Length > MaxMidiBytes) return BadRequest(new { message = "A MIDI file may have at most 1 MB" });
        try
        {
            using Stream stream = file.OpenReadStream();
            return Ok(player.Load(stream, Path.GetFileNameWithoutExtension(file.FileName)));
        }
        catch (InvalidDataException ex) { return BadRequest(new { message = ex.Message }); }
    }

    [HttpPut("mapping")]
    public IActionResult Remap(PlayerMappingRequestDto request)
    {
        if (!LocalOrigin.IsAllowed(Request)) return StatusCode(403, new { message = "Local origin required" });
        try
        {
            var overrides = (request.Overrides ?? [])
                .Select(manual => new TrackOverride(manual.Track, (manual.Devices ?? []).Select(Device.Parse).ToList()))
                .ToList();
            return Ok(player.Remap(overrides));
        }
        catch (FormatException ex) { return BadRequest(new { message = ex.Message }); }
        catch (ArgumentException ex) { return BadRequest(new { message = ex.Message }); }
        catch (InvalidOperationException ex) { return Conflict(new { message = ex.Message }); }
    }
}
