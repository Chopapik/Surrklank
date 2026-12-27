using Surrklank.Features.Player.Arrangers;
using Surrklank.Features.Player.DTOs;
using Surrklank.Features.Player.Midi;
using Surrklank.Features.Player.Plan;

namespace Surrklank.Features.Player;

// Music player (docs/decisions/music-player.md): holds one song, arranges it and shows the
// mapping. PlayerDeviceService sends the plan to the ESP32 and plays it there.
public sealed class PlayerService(IArranger arranger, IPlayerMappingStore mappings)
{
    private readonly object _sync = new();
    private Song? _song;
    private IReadOnlyList<TrackOverride> _overrides = [];
    private PerformancePlan? _plan;
    // Raised by every new song or mapping, so the UI can tell whether the ESP32 has this plan.
    private int _revision;
    // The JSON file holding this song's manual mapping, and how many of its tracks no longer
    // matched the MIDI file (index and name) and were left to the arranger.
    private string? _mappingFile;
    private int _mappingIgnored;

    public sealed record CurrentPlan(string Name, int Revision, PerformancePlan Plan);

    public CurrentPlan PlanForUpload()
    {
        lock (_sync)
            return _song is null || _plan is null
                ? throw new InvalidOperationException("Najpierw wczytaj plik MIDI.")
                : new CurrentPlan(_song.Name, _revision, _plan);
    }

    public PlayerSongDto? Current()
    {
        lock (_sync)
            return _song is null || _plan is null ? null : Describe(_song, _plan);
    }

    // A new song replaces the previous one. It starts from the mapping saved for a MIDI file
    // of the same name, else from the arranger's automatic mapping.
    public PlayerSongDto Load(Stream midi, string name)
    {
        Song song = MidiSongReader.Read(midi, name);
        (IReadOnlyList<TrackOverride> overrides, int ignored) = Restore(song);
        PerformancePlan plan;
        try { plan = arranger.Arrange(song, overrides); }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException)
        {
            // The saved devices no longer fit together (for example edited by hand); play automatically.
            (overrides, ignored) = ([], overrides.Count + ignored);
            plan = arranger.Arrange(song, overrides);
        }
        lock (_sync)
        {
            (_song, _overrides, _plan) = (song, overrides, plan);
            _mappingFile = overrides.Count > 0 || ignored > 0 ? mappings.PathOf(song.Name) : null;
            _mappingIgnored = ignored;
            _revision++;
            return Describe(song, plan);
        }
    }

    // Applies the manual mapping and saves it for this MIDI file; no overrides deletes the file.
    public PlayerSongDto Remap(IReadOnlyList<TrackOverride> overrides)
    {
        lock (_sync)
        {
            Song song = _song ?? throw new InvalidOperationException("Najpierw wczytaj plik MIDI.");
            PerformancePlan plan = arranger.Arrange(song, overrides);
            var names = song.Tracks.ToDictionary(track => track.Index, track => track.Name);
            _mappingFile = mappings.Save(new SavedSongMapping(song.Name, plan.Arranger.ToString(), overrides
                .Select(manual => new SavedTrackMapping(manual.Track, names.GetValueOrDefault(manual.Track, ""),
                    PartDevicesConverter.FromParts(manual.Parts)))
                .ToList()));
            _mappingIgnored = 0;
            (_overrides, _plan) = (overrides, plan);
            _revision++;
            return Describe(song, plan);
        }
    }

    public PlayerPreviewDto? Preview()
    {
        Song? song;
        PerformancePlan? plan;
        int revision;
        lock (_sync) (song, plan, revision) = (_song, _plan, _revision);
        if (song is null || plan is null) return null;
        var tracks = song.Tracks.Select(track =>
        {
            var parts = NoteParts.PartsBySourceId(track);
            return new PlayerPreviewTrackDto(track.Index, track.Notes
                .Select(note => new[] { note.StartS, note.LengthS, note.Key, note.Velocity, parts[note.SourceId] })
                .ToList());
        }).ToList();
        var notes = plan.Notes.Select(note => new[] { note.StartS, note.LengthS, note.FrequencyHz, note.Strength }).ToList();
        return new PlayerPreviewDto(revision, tracks, notes);
    }

    private (IReadOnlyList<TrackOverride> Overrides, int Ignored) Restore(Song song)
    {
        SavedSongMapping? saved = mappings.Load(song.Name);
        if (saved is null) return ([], 0);
        var overrides = new List<TrackOverride>();
        foreach (SavedTrackMapping track in saved.Tracks ?? [])
        {
            SongTrack? match = song.Tracks.FirstOrDefault(candidate => candidate.Index == track.Track);
            if (match?.Name != track.Name) continue;
            try
            {
                var parts = PartDevicesConverter.ToParts(track.Devices);
                // Up to A v2 several devices of a tone track all played the same notes, so a file
                // saved then keeps that meaning: one part with every device. Drum lists were
                // already kick, snare, cymbals.
                if (saved.Arranger is "A v1" or "A v2" && !match.IsDrums)
                    parts = [parts.SelectMany(part => part).ToList()];
                overrides.Add(new TrackOverride(track.Track, parts));
            }
            catch (FormatException) { }
        }
        return (overrides, (saved.Tracks?.Count ?? 0) - overrides.Count);
    }

    private PlayerSongDto Describe(Song song, PerformancePlan plan)
    {
        var assignments = plan.Assignments.ToDictionary(assignment => assignment.Track);
        var tracks = song.Tracks.Select(track =>
        {
            assignments.TryGetValue(track.Index, out TrackAssignment? assignment);
            return new PlayerTrackDto(track.Index, track.Name, track.Channel + 1, track.Program, track.IsDrums,
                track.Notes.Count,
                track.Notes.Count > 0 ? track.Notes.Min(note => note.Key) : null,
                track.Notes.Count > 0 ? track.Notes.Max(note => note.Key) : null,
                NoteParts.LargestChord(track),
                assignment is null ? [] : PartDevicesConverter.FromParts(assignment.Parts),
                assignment?.Voice.ToString().ToLowerInvariant(), assignment?.Rule);
        }).ToList();

        var bySource = plan.Notes.GroupBy(note => note.SourceId).ToList();
        var summary = new PlayerSummaryDto(
            song.Tracks.Sum(track => track.Notes.Count),
            bySource.Count(group => group.Any(note => note.OctaveShift == 0)),
            bySource.Count(group => group.All(note => note.OctaveShift != 0)),
            bySource.Count(group => group.Any(note => note.Shortened)),
            plan.Omissions.GroupBy(omission => omission.Reason)
                .ToDictionary(group => SnakeCase(group.Key.ToString()), group => group.Count()));

        var ranges = arranger.RangesHz.ToDictionary(range => range.Key.ToString().ToUpperInvariant(),
            range => $"{range.Value.Min:0}-{range.Value.Max:0}");
        return new PlayerSongDto(song.Name, _revision, song.LengthS,
            new PlayerArrangerDto(plan.Arranger.Variant, plan.Arranger.Version), tracks, summary, ranges,
            _mappingFile, _mappingIgnored);
    }

    private static string SnakeCase(string name) =>
        string.Concat(name.Select((letter, index) =>
            char.IsUpper(letter) && index > 0 ? "_" + char.ToLowerInvariant(letter) : char.ToLowerInvariant(letter).ToString()));
}
