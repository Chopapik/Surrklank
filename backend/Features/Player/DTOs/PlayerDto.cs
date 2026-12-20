namespace Surrklank.Features.Player.DTOs;

// Devices: written "FDD 3", "LSM 1", "HDD 4"; an empty list skips the track.
public sealed record TrackOverrideDto(int Track, IReadOnlyList<string> Devices);
public sealed record PlayerMappingRequestDto(IReadOnlyList<TrackOverrideDto> Overrides);

// Rule: the arranger rule that chose the devices (drums, vocal, busiest, manual, skipped)
// or null when no device was free. Keys are MIDI note numbers (60 = middle C).
public sealed record PlayerTrackDto(int Index, string Name, int Channel, int? Program, bool Drums,
    int NoteCount, int? LowestKey, int? HighestKey, IReadOnlyList<string> Devices, string? Voice, string? Rule);

// Note counts of the arranger loss (thesis P2): every source note is played as written,
// shifted by whole octaves, or omitted with a reason. Doubled notes count once.
public sealed record PlayerSummaryDto(int SourceNotes, int AsWritten, int Shifted, int Shortened,
    IReadOnlyDictionary<string, int> Omitted);

public sealed record PlayerArrangerDto(string Variant, int Version);

// MappingFile: the JSON file holding this song's manual mapping, null while it has none.
// MappingIgnored: saved tracks that no longer match the MIDI file and went to the arranger.
public sealed record PlayerSongDto(string Name, int Revision, double LengthS, PlayerArrangerDto Arranger, IReadOnlyList<PlayerTrackDto> Tracks,
    PlayerSummaryDto Summary, IReadOnlyDictionary<string, string> RangesHz, string? MappingFile, int MappingIgnored);
