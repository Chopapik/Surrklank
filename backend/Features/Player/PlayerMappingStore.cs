using System.Text.Json;
using System.Text.Json.Serialization;
using Surrklank.Features.Player.DTOs;

namespace Surrklank.Features.Player;

// One saved manual mapping: the track index plus its name, so a changed MIDI file with
// different tracks does not get devices meant for another track. Devices: one list per part
// (TrackOverrideDto); older files with one device string or null per part still load.
public sealed record SavedTrackMapping(int Track, string Name,
    [property: JsonConverter(typeof(PartDevicesConverter))] IReadOnlyList<IReadOnlyList<string>> Devices);

public sealed record SavedSongMapping(string Song, string Arranger, IReadOnlyList<SavedTrackMapping> Tracks);

// Keeps the hand-made device mapping of each MIDI file between songs and app restarts.
public interface IPlayerMappingStore
{
    SavedSongMapping? Load(string song);
    // Returns the path written; an empty mapping deletes the file and returns null.
    string? Save(SavedSongMapping mapping);
    string PathOf(string song);
}

// data/player-mappings/<MIDI file name>.json in the repository, one readable file per song,
// keyed by the file name so the user can find, copy or edit it by hand.
public sealed class JsonPlayerMappingStore(IWebHostEnvironment environment) : IPlayerMappingStore
{
    private static readonly JsonSerializerOptions Options = new()
    {
        WriteIndented = true,
        PropertyNamingPolicy = JsonNamingPolicy.SnakeCaseLower,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
    };

    private readonly string _folder =
        Path.GetFullPath(Path.Combine(environment.ContentRootPath, "..", "data", "player-mappings"));

    public string PathOf(string song)
    {
        string safe = string.Concat(song.Select(letter =>
            char.IsLetterOrDigit(letter) || letter is '-' or '_' or ' ' or '.' ? letter : '_')).Trim(' ', '.');
        return Path.Combine(_folder, (safe.Length == 0 ? "song" : safe) + ".json");
    }

    public SavedSongMapping? Load(string song)
    {
        string path = PathOf(song);
        if (!File.Exists(path)) return null;
        try { return JsonSerializer.Deserialize<SavedSongMapping>(File.ReadAllText(path), Options); }
        catch (JsonException) { return null; }
    }

    public string? Save(SavedSongMapping mapping)
    {
        string path = PathOf(mapping.Song);
        if (mapping.Tracks.Count == 0)
        {
            File.Delete(path);
            return null;
        }
        Directory.CreateDirectory(_folder);
        File.WriteAllText(path, JsonSerializer.Serialize(mapping, Options));
        return path;
    }
}
