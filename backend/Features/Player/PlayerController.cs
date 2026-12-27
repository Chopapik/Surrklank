using Microsoft.AspNetCore.Mvc;
using Surrklank.Features.Connection;
using Surrklank.Features.Player.Arrangers;
using Surrklank.Features.Player.DTOs;
using Surrklank.Features.Player.Plan;
using Surrklank.Shared.Http;

namespace Surrklank.Features.Player;

[ApiController]
[Route("api/player")]
public sealed class PlayerController(PlayerService player, PlayerDeviceService device) : ControllerBase
{
    private const long MaxMidiBytes = 1024 * 1024;

    [HttpGet("song")]
    public IActionResult Current() =>
        player.Current() is { } song ? Ok(song) : NotFound(new { message = "Najpierw wczytaj plik MIDI." });

    // Multipart form with one field "file".
    [HttpPost("song")]
    [RequestSizeLimit(MaxMidiBytes + 64 * 1024)]
    public IActionResult Load(IFormFile? file)
    {
        if (!LocalOrigin.IsAllowed(Request)) return StatusCode(403, new { message = LocalOrigin.Refused });
        if (file is null || file.Length == 0) return BadRequest(new { message = "Wybierz plik MIDI (.mid), który nie jest pusty." });
        if (file.Length > MaxMidiBytes) return BadRequest(new { message = "Plik MIDI jest za duży. Wybierz plik do 1 MB." });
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
        if (!LocalOrigin.IsAllowed(Request)) return StatusCode(403, new { message = LocalOrigin.Refused });
        try
        {
            var overrides = (request.Overrides ?? [])
                .Select(manual => new TrackOverride(manual.Track, PartDevicesConverter.ToParts(manual.Devices)))
                .ToList();
            return Ok(player.Remap(overrides));
        }
        catch (FormatException ex) { return BadRequest(new { message = ex.Message }); }
        catch (ArgumentException ex) { return BadRequest(new { message = ex.Message }); }
        catch (InvalidOperationException ex) { return Conflict(new { message = ex.Message }); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            return StatusCode(500, new { message = "Nie zapisano przypisania. Sprawdź wolne miejsce i prawa do folderu data/player-mappings, a potem spróbuj ponownie. Szczegóły: " + ex.Message });
        }
    }

    // The current song's notes and plan for the browser preview.
    [HttpGet("preview")]
    public IActionResult Preview() =>
        player.Preview() is { } preview ? Ok(preview) : NotFound(new { message = "Najpierw wczytaj plik MIDI." });

    // Sends the plan shown in the table to the ESP32 (FFF3); refused while a song plays there.
    [HttpPost("upload")]
    public Task<IActionResult> UploadAsync(CancellationToken cancellation) =>
        RunAsync(() => device.UploadAsync(cancellation));

    // Starts the song on the ESP32, or resumes it after a pause.
    [HttpPost("play")]
    public Task<IActionResult> PlayAsync(CancellationToken cancellation) => RunAsync(() => device.PlayAsync(cancellation));

    [HttpPost("pause")]
    public Task<IActionResult> PauseAsync(CancellationToken cancellation) => RunAsync(() => device.PauseAsync(cancellation));

    // Back to the start without parking (panel PREV).
    [HttpPost("restart")]
    public Task<IActionResult> RestartAsync(CancellationToken cancellation) =>
        RunAsync(() => device.RestartAsync(cancellation));

    // Ends the song and parks its floppy drives.
    [HttpPost("stop")]
    public Task<IActionResult> StopAsync(CancellationToken cancellation) => RunAsync(() => device.StopAsync(cancellation));

    private async Task<IActionResult> RunAsync(Func<Task> action)
    {
        if (!LocalOrigin.IsAllowed(Request)) return StatusCode(403, new { message = LocalOrigin.Refused });
        try
        {
            await action();
            return Ok(device.Snapshot());
        }
        catch (DeviceBusyException ex) { return Conflict(new { message = ex.Message, operation = ex.Operation }); }
        catch (InvalidOperationException ex) { return Conflict(new { message = ex.Message }); }
        catch (Exception ex) when (ex is not OperationCanceledException) { return StatusCode(503, new { message = "Nie wiadomo, czy ESP32 wykonał polecenie. Sprawdź stan utworu, zanim spróbujesz ponownie. Szczegóły: " + ex.Message }); }
    }
}
