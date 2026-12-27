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
                $"Część utworu zgubiła się po drodze (ESP32 odebrał {received} z {sent} bajtów). Wyślij go ponownie.");
    }

    private static void Expect(string reply, string expected)
    {
        if (reply != expected)
            throw Refused(reply);
    }

    public static InvalidOperationException Refused(string reply) => new(reply switch
    {
        "ERR COMMAND" => "To firmware nie ma odtwarzacza. Wgraj aktualne firmware w widoku Serwis.",
        "ERR PLR BUSY" => "ESP32 gra utwór albo próbę z Laboratorium. Kliknij „Stop wszystko” i wyślij utwór ponownie.",
        "ERR PLR MEMORY" => "ESP32 nie ma miejsca na ten utwór. Wgraj aktualne firmware w widoku Serwis.",
        "ERR PLR STORAGE" => "ESP32 nie zapisał utworu w pamięci. Wyślij go ponownie.",
        "ERR PLR OFFSET" => "Część utworu zgubiła się po drodze. Wyślij go ponownie.",
        "ERR PLR SIZE" => "ESP32 odebrał niepełny utwór. Wyślij go ponownie.",
        "ERR PLR CHECKSUM" => "Utwór uszkodził się po drodze. Wyślij go ponownie.",
        "ERR PLR FORMAT" => "To firmware nie rozumie formatu utworu. Wgraj aktualne firmware w widoku Serwis.",
        "ERR PLR IDLE" => "ESP32 przerwał odbieranie utworu, być może przez restart. Wyślij go ponownie.",
        "ERR PLR BUS" => "Utwór wymaga włączonego ATX z PWR_OK, wyłączonego trybu serwisowego i zatrzymanego Laboratorium. Sprawdź to i kliknij „Graj”.",
        "ERR PLR STATE" => "Tego polecenia nie można teraz wykonać. Sprawdź stan utworu i czy FDD nie pracują w Laboratorium.",
        "ERR PLR EMPTY" => "Na ESP32 nie ma utworu. Kliknij „Wyślij do ESP32”.",
        _ when reply.StartsWith("ERR PLR ") => $"ESP32 odrzucił utwór (kod {reply[8..]}). Wczytaj plik MIDI ponownie i wyślij utwór; jeśli to nie pomoże, wgraj aktualne firmware.",
        _ => DeviceReply.Explain(reply),
    });
}
