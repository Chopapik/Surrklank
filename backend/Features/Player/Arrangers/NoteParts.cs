using Surrklank.Features.Player.Midi;

namespace Surrklank.Features.Player.Arrangers;

// The part of a track each note belongs to, numbered from 1. A track's device list is
// positional: device 1 plays part 1, device 2 part 2, and so on.
// Tone track: notes starting together form a chord and are ranked by pitch, 1 = highest,
// because the top note usually carries the melody and a one-device track should keep it.
// Drum track: 1 kick, 2 snare, 3 hi-hat and cymbals, 0 for other drum sounds.
// The player preview uses the same parts, so "Nuta 2" sounds like what device 2 gets.
public static class NoteParts
{
    private static readonly HashSet<int> KickKeys = [35, 36];
    private static readonly HashSet<int> SnareKeys = [37, 38, 39, 40];
    private static readonly HashSet<int> CymbalKeys = [42, 44, 46, 49, 51, 52, 53, 55, 57, 59];

    public const int DrumParts = 3;

    public static int DrumPart(int key) =>
        KickKeys.Contains(key) ? 1 : SnareKeys.Contains(key) ? 2 : CymbalKeys.Contains(key) ? 3 : 0;

    // Chords in time order, each sorted from the highest note down (equal keys: longer first).
    public static IEnumerable<IReadOnlyList<SongNote>> Chords(SongTrack track) =>
        track.Notes.GroupBy(note => Microseconds(note.StartS)).OrderBy(group => group.Key)
            .Select(group => (IReadOnlyList<SongNote>)group.OrderByDescending(note => note.Key)
                .ThenByDescending(note => note.LengthS).ThenBy(note => note.SourceId).ToList());

    public static IReadOnlyDictionary<int, int> PartsBySourceId(SongTrack track) =>
        track.IsDrums
            ? track.Notes.ToDictionary(note => note.SourceId, note => DrumPart(note.Key))
            : Chords(track).SelectMany(chord => chord.Select((note, index) => (note.SourceId, Part: index + 1)))
                .ToDictionary(item => item.SourceId, item => item.Part);

    // The most notes the track starts at one moment: how many devices can play its chords.
    public static int LargestChord(SongTrack track) =>
        track.IsDrums ? DrumParts : track.Notes.Count == 0 ? 0 : Chords(track).Max(chord => chord.Count);

    public static long Microseconds(double seconds) => (long)Math.Round(seconds * 1_000_000);
}
