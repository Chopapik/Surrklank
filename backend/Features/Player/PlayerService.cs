using Surrklank.Features.Player.Arrangers;
using Surrklank.Features.Player.DTOs;
using Surrklank.Features.Player.Midi;
using Surrklank.Features.Player.Plan;

namespace Surrklank.Features.Player;

// Music player (docs/decisions/music-player.md): holds one song, arranges it and shows the
// mapping. Upload to the ESP32 and playback come in later steps; nothing here talks to
// the device yet.
public sealed class PlayerService(IArranger arranger)
{
    private readonly object _sync = new();
    private Song? _song;
    private IReadOnlyList<TrackOverride> _overrides = [];
    private PerformancePlan? _plan;

    public PlayerSongDto? Current()
    {
        lock (_sync)
            return _song is null || _plan is null ? null : Describe(_song, _plan);
    }

    // A new song replaces the previous one and starts from the arranger's automatic mapping.
    public PlayerSongDto Load(Stream midi, string name)
    {
        Song song = MidiSongReader.Read(midi, name);
        PerformancePlan plan = arranger.Arrange(song, []);
        lock (_sync)
        {
            (_song, _overrides, _plan) = (song, [], plan);
            return Describe(song, plan);
        }
    }

    public PlayerSongDto Remap(IReadOnlyList<TrackOverride> overrides)
    {
        lock (_sync)
        {
            Song song = _song ?? throw new InvalidOperationException("Load a MIDI file first");
            PerformancePlan plan = arranger.Arrange(song, overrides);
            (_overrides, _plan) = (overrides, plan);
            return Describe(song, plan);
        }
    }

    private static PlayerSongDto Describe(Song song, PerformancePlan plan)
    {
        var assignments = plan.Assignments.ToDictionary(assignment => assignment.Track);
        var tracks = song.Tracks.Select(track =>
        {
            assignments.TryGetValue(track.Index, out TrackAssignment? assignment);
            return new PlayerTrackDto(track.Index, track.Name, track.Channel + 1, track.Program, track.IsDrums,
                track.Notes.Count,
                track.Notes.Count > 0 ? track.Notes.Min(note => note.Key) : null,
                track.Notes.Count > 0 ? track.Notes.Max(note => note.Key) : null,
                assignment?.Devices.Select(device => device.ToString()).ToList() ?? [],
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

        var ranges = ArrangerA.RangesHz.ToDictionary(range => range.Key.ToString().ToUpperInvariant(),
            range => $"{range.Value.Min:0}-{range.Value.Max:0}");
        return new PlayerSongDto(song.Name, song.LengthS,
            new PlayerArrangerDto(plan.Arranger.Variant, plan.Arranger.Version), tracks, summary, ranges);
    }

    private static string SnakeCase(string name) =>
        string.Concat(name.Select((letter, index) =>
            char.IsUpper(letter) && index > 0 ? "_" + char.ToLowerInvariant(letter) : char.ToLowerInvariant(letter).ToString()));
}
