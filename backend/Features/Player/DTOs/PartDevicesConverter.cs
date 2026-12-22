using System.Text.Json;
using System.Text.Json.Serialization;
using Surrklank.Features.Player.Plan;

namespace Surrklank.Features.Player.DTOs;

// Reads a track's devices per part: each element is a list of devices ("FDD 1", "FDD 5" play
// that part together), and also, for mapping files saved before parts could be doubled, a single
// device string or null (one device or none). Writes lists only.
public sealed class PartDevicesConverter : JsonConverter<IReadOnlyList<IReadOnlyList<string>>>
{
    public override IReadOnlyList<IReadOnlyList<string>> Read(ref Utf8JsonReader reader, Type typeToConvert,
        JsonSerializerOptions options)
    {
        if (reader.TokenType == JsonTokenType.Null) return [];
        if (reader.TokenType != JsonTokenType.StartArray) throw new JsonException("devices must be a list");
        var parts = new List<IReadOnlyList<string>>();
        while (reader.Read() && reader.TokenType != JsonTokenType.EndArray)
            parts.Add(reader.TokenType switch
            {
                JsonTokenType.Null => [],
                JsonTokenType.String => string.IsNullOrWhiteSpace(reader.GetString()) ? [] : [reader.GetString()!],
                JsonTokenType.StartArray => ReadPart(ref reader),
                _ => throw new JsonException("A part is a list of devices"),
            });
        return parts;
    }

    private static List<string> ReadPart(ref Utf8JsonReader reader)
    {
        var devices = new List<string>();
        while (reader.Read() && reader.TokenType != JsonTokenType.EndArray)
        {
            if (reader.TokenType != JsonTokenType.String) throw new JsonException("A device is a string such as \"FDD 1\"");
            if (!string.IsNullOrWhiteSpace(reader.GetString())) devices.Add(reader.GetString()!);
        }
        return devices;
    }

    public override void Write(Utf8JsonWriter writer, IReadOnlyList<IReadOnlyList<string>> value,
        JsonSerializerOptions options)
    {
        writer.WriteStartArray();
        foreach (IReadOnlyList<string> part in value)
        {
            writer.WriteStartArray();
            foreach (string device in part) writer.WriteStringValue(device);
            writer.WriteEndArray();
        }
        writer.WriteEndArray();
    }

    public static IReadOnlyList<IReadOnlyList<Device>> ToParts(IReadOnlyList<IReadOnlyList<string>>? parts) =>
        (parts ?? []).Select(part => (IReadOnlyList<Device>)part.Select(Device.Parse).ToList()).ToList();

    public static IReadOnlyList<IReadOnlyList<string>> FromParts(IReadOnlyList<IReadOnlyList<Device>> parts) =>
        parts.Select(part => (IReadOnlyList<string>)part.Select(device => device.ToString()).ToList()).ToList();
}
