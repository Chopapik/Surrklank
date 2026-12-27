using System.Buffers.Binary;

namespace Surrklank.Features.Player.Plan;

// The plan as the ESP32 receives it over FFF3 (docs/BLE-PROTOCOL.md#fff3-song-plan-upload).
// Count: records in Bytes. Dropped: tones shorter than 1 ms and hits or tones that collide on
// one device once times are rounded to whole milliseconds. Clipped: tones cut to 60 s.
public sealed record EncodedPlan(byte[] Bytes, int Count, uint Crc, int LengthMs, int Dropped, int Clipped);

// Turns a performance plan into the firmware's note records: an 8-byte header (format 1,
// record size 12, note count), then one 12-byte record per note sorted by start, CRC-32
// over everything. Must match firmware/include/song_plan.h.
public static class PlanEncoder
{
    public const ushort Format = 1;
    public const int HeaderSize = 8, RecordSize = 12;
    // firmware plan::max_notes: the 1 MiB song flash partition at 16 bytes a note.
    public const int MaxNotes = 65536;
    // The engines' longest tone (fdd/lsm max_duration_ms); an HDD only hits.
    public const int MaxToneMs = 60000;

    private sealed record Record(uint StartMs, uint EndMs, uint Value, Device Device, bool Hit);

    public static EncodedPlan Encode(PerformancePlan plan)
    {
        int dropped = 0, clipped = 0;
        var rounded = new List<Record>(plan.Notes.Count);
        foreach (PlanNote note in plan.Notes)
        {
            uint start = Milliseconds(note.StartS);
            if (note.Voice == Voice.Hit)
            {
                rounded.Add(new Record(start, start, (uint)Math.Clamp(note.Strength, 1, 10), note.Device, true));
                continue;
            }
            // The end is rounded on its own, so a note that ends exactly when the next starts
            // still meets it after rounding (legato keeps working).
            uint end = Milliseconds(note.StartS + note.LengthS);
            if (end <= start)
            {
                dropped++;
                continue;
            }
            if (end - start > MaxToneMs)
            {
                end = start + MaxToneMs;
                clipped++;
            }
            rounded.Add(new Record(start, end, (uint)Math.Round(note.FrequencyHz * 1000), note.Device, false));
        }

        // The firmware refuses unsorted starts and two notes at once on one device.
        var kept = new List<Record>(rounded.Count);
        var busyUntil = new Dictionary<Device, uint>();
        var lastHit = new Dictionary<Device, uint>();
        foreach (Record record in rounded.OrderBy(r => r.StartMs).ThenBy(r => r.Device.Instrument).ThenBy(r => r.Device.Number))
        {
            bool collides = record.Hit
                ? lastHit.TryGetValue(record.Device, out uint hit) && hit == record.StartMs
                : busyUntil.TryGetValue(record.Device, out uint until) && record.StartMs < until;
            if (collides)
            {
                dropped++;
                continue;
            }
            if (record.Hit)
                lastHit[record.Device] = record.StartMs;
            else
                busyUntil[record.Device] = record.EndMs;
            kept.Add(record);
        }

        if (kept.Count == 0)
            throw new InvalidOperationException("Żadna nuta nie ma urządzenia. Przypisz urządzenia do ścieżek, kliknij „Zastosuj przypisanie” i wyślij utwór ponownie.");
        if (kept.Count > MaxNotes)
            throw new InvalidOperationException($"Utwór ma {kept.Count} nut, a ESP32 mieści {MaxNotes}. Wyłącz część ścieżek („–”), zastosuj przypisanie i wyślij go ponownie.");

        var bytes = new byte[HeaderSize + RecordSize * kept.Count];
        BinaryPrimitives.WriteUInt16LittleEndian(bytes, Format);
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(2), RecordSize);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(4), (uint)kept.Count);
        for (int i = 0; i < kept.Count; i++)
        {
            Record record = kept[i];
            Span<byte> span = bytes.AsSpan(HeaderSize + RecordSize * i, RecordSize);
            BinaryPrimitives.WriteUInt32LittleEndian(span, record.StartMs);
            BinaryPrimitives.WriteUInt32LittleEndian(span[4..], record.Value);
            BinaryPrimitives.WriteUInt16LittleEndian(span[8..], (ushort)(record.EndMs - record.StartMs));
            span[10] = (byte)((int)record.Device.Instrument | (record.Hit ? 0x10 : 0));
            span[11] = (byte)record.Device.Number;
        }
        int length = (int)kept.Max(record => record.EndMs);
        return new EncodedPlan(bytes, kept.Count, Crc32(bytes), length, dropped, clipped);
    }

    // Standard CRC-32 (IEEE, as zlib); the firmware computes the same over the received bytes.
    public static uint Crc32(ReadOnlySpan<byte> data)
    {
        uint crc = 0xFFFFFFFF;
        foreach (byte value in data)
        {
            crc ^= value;
            for (int bit = 0; bit < 8; bit++)
                crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
        return ~crc;
    }

    private static uint Milliseconds(double seconds) => (uint)Math.Max(0, Math.Round(seconds * 1000));
}
