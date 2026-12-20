using System.Text.Json.Serialization;

namespace Surrklank.Features.Player.DTOs;

// Devices: one list per part of the track, devices written "FDD 3", "LSM 1", "HDD 4". Part 1 is
// the highest note of each chord, part 2 the next (drums: kick, snare, cymbals); every device of
// a part plays it, an empty part is left out and an empty list skips the track. A single string
// or null per part is read as one device or none (mapping files saved before doubling).
public sealed record TrackOverrideDto(int Track,
    [property: JsonConverter(typeof(PartDevicesConverter))] IReadOnlyList<IReadOnlyList<string>> Devices);
public sealed record PlayerMappingRequestDto(IReadOnlyList<TrackOverrideDto> Overrides);

// Rule: the arranger rule that chose the devices (drums, vocal, busiest, manual, skipped)
// or null when no device was free. Keys are MIDI note numbers (60 = middle C).
// Parts: how many parts the track has (its largest chord; 3 for drums). Devices: one list per
// part like in TrackOverrideDto.
public sealed record PlayerTrackDto(int Index, string Name, int Channel, int? Program, bool Drums,
    int NoteCount, int? LowestKey, int? HighestKey, int Parts, IReadOnlyList<IReadOnlyList<string>> Devices,
    string? Voice, string? Rule);

// Note counts of the arranger loss (thesis P2): every source note is played as written,
// shifted by whole octaves, or omitted with a reason. Doubled notes count once.
public sealed record PlayerSummaryDto(int SourceNotes, int AsWritten, int Shifted, int Shortened,
    IReadOnlyDictionary<string, int> Omitted);

public sealed record PlayerArrangerDto(string Variant, int Version);

// MappingFile: the JSON file holding this song's manual mapping, null while it has none.
// MappingIgnored: saved tracks that no longer match the MIDI file and went to the arranger.
// The notes for the browser preview, as number arrays to keep the response small.
// Track notes: [start s, length s, MIDI key, velocity, part] as written in the file (part as in
// PlayerTrackDto, 0 for a drum sound without a part). Plan: [start s, length s, frequency Hz,
// HDD strength] of every plan note, frequency 0 for an HDD hit.
public sealed record PlayerPreviewTrackDto(int Index, IReadOnlyList<double[]> Notes);
public sealed record PlayerPreviewDto(int Revision, IReadOnlyList<PlayerPreviewTrackDto> Tracks,
    IReadOnlyList<double[]> Plan);

public sealed record PlayerSongDto(string Name, int Revision, double LengthS, PlayerArrangerDto Arranger, IReadOnlyList<PlayerTrackDto> Tracks,
    PlayerSummaryDto Summary, IReadOnlyDictionary<string, string> RangesHz, string? MappingFile, int MappingIgnored);
