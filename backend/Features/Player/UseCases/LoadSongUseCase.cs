using System.Buffers.Binary;
using System.Text.Json;
using Surrklank.Features.Connection;
using Surrklank.Features.Player.Plan;

namespace Surrklank.Features.Player.UseCases;

// Uploads an encoded plan to the ESP32 (docs/BLE-PROTOCOL.md#fff3-song-plan-upload):
// PLR BEGIN on FFF1, the bytes as FFF3 writes without response, each with its byte offset,
// then PLR END with the CRC-32. The caller holds the reservation for the whole upload.
public static class LoadSongUseCase
{
    // How many bytes go out between two checks that the ESP32 received every one, because a
    // write without response has no reply and a lost one would otherwise show only at PLR END.
    private const int CheckEveryBytes = 4096;

    // Returns the song length the firmware computed.
    public static async Task<int> ExecuteAsync(IDeviceOperation operation, EncodedPlan plan, CancellationToken cancellation)
    {
        Expect(await operation.SendCommandAsync($"PLR BEGIN {plan.Count}", cancellation), "PLR OK");
        int payload = operation.SongChunkCapacity - 4;
        int sinceCheck = 0;
        for (int offset = 0; offset < plan.Bytes.Length; offset += payload)
        {
            int size = Math.Min(payload, plan.Bytes.Length - offset);
            var chunk = new byte[4 + size];
            BinaryPrimitives.WriteUInt32LittleEndian(chunk, (uint)offset);
            plan.Bytes.AsSpan(offset, size).CopyTo(chunk.AsSpan(4));
            await operation.WriteSongChunkAsync(chunk, cancellation);
            sinceCheck += size;
            if (sinceCheck >= CheckEveryBytes && offset + size < plan.Bytes.Length)
            {
                await CheckReceivedAsync(operation, offset + size, cancellation);
                sinceCheck = 0;
            }
        }

        string reply = await operation.SendCommandAsync($"PLR END {plan.Crc:x8}", cancellation);
        string[] parts = reply.Split(' ');
        if (parts is ["PLR", "LOADED", var count, var length] && count == plan.Count.ToString() &&
            int.TryParse(length, out int lengthMs))
            return lengthMs;
        throw Refused(reply);
    }

    private static async Task CheckReceivedAsync(IDeviceOperation operation, int sent, CancellationToken cancellation)
    {
        string reply = await operation.SendCommandAsync("PLR INFO", cancellation);
        int received = JsonSerializer.Deserialize<JsonElement>(reply).GetProperty("received").GetInt32();
        if (received != sent)
            throw new InvalidOperationException(
                $"The ESP32 received {received} of {sent} song bytes; a write was lost on the way, try again");
    }

    private static void Expect(string reply, string expected)
    {
        if (reply != expected)
            throw Refused(reply);
    }

    public static InvalidOperationException Refused(string reply) => new(reply switch
    {
        "ERR COMMAND" => "The firmware has no music player; upload the current firmware",
        "ERR PLR BUSY" => "A song or a Laboratory instrument is active on the ESP32; stop it first",
        "ERR PLR MEMORY" => "The ESP32 has no song flash partition for this many notes; flash the current firmware over USB",
        "ERR PLR STORAGE" => "The ESP32 could not write the song to its flash; try again",
        "ERR PLR OFFSET" => "A song write was lost on the way; try again",
        "ERR PLR SIZE" => "The ESP32 received a different number of song bytes than announced; try again",
        "ERR PLR CHECKSUM" => "The song arrived damaged (CRC mismatch); try again",
        "ERR PLR FORMAT" => "The firmware does not understand this plan format",
        "ERR PLR IDLE" => "The ESP32 lost the upload (did it restart?); try again",
        "ERR PLR BUS" => "Playing needs ATX ON with PWR_OK, no service mode and no Laboratory tone",
        "ERR PLR STATE" => "The song is not in a state for this command, or an FDD is busy with Laboratory work",
        "ERR PLR EMPTY" => "No song on the ESP32; send it first",
        _ when reply.StartsWith("ERR PLR ") => "The ESP32 refused the plan: " + reply[8..].ToLowerInvariant(),
        _ => reply,
    });
}
