using System.Text.RegularExpressions;
using Surrklank.Features.Player.Midi;
using Surrklank.Features.Player.Plan;

namespace Surrklank.Features.Player.Arrangers;

// Thesis variant A, rule version 3 (docs/decisions/music-player.md, "Arranger A rules"):
// fixed rules of thumb, no device profiles. Manual overrides take their devices first,
// then drums go to HDD 1-3 as hits, the vocal track goes to LSM 1, and
// every other track takes the next free device of FDD 1-12, LSM 2-4, LSM 1, busiest track
// first. A track has a device list per part (NoteParts): part N is the N-th highest note of
// each chord, so one part keeps the highest note (skyline) and three parts play a three-note
// chord; every device of a part plays it (doubling). A device plays one note at a time: a note
// is cut when the next note of its part starts. An HDD only hits, so only drum tracks use it.
public sealed partial class ArrangerA : IArranger
{
    // Raise the version whenever a rule changes, so plans and results name the rules they used.
    // v2: the vocal is no longer doubled on HDD 4, because HDDs play no tones.
    // v3: a track's devices are grouped by part: parts split its chords, devices of one part double it.
    public ArrangerId Id { get; } = new("A", 3);

    // Nominal ranges set by the user for variant A, not measured (FDD in STEP pulses/s).
    // LSM stops at 300 Hz, because the firmware LSM engine refuses higher rates (CPU load).
    private static readonly IReadOnlyDictionary<Instrument, (double Min, double Max)> NominalRangesHz =
        new Dictionary<Instrument, (double, double)>
        {
            [Instrument.Fdd] = (50, 200),
            [Instrument.Lsm] = (50, 300),
        };

    public IReadOnlyDictionary<Instrument, (double Min, double Max)> RangesHz => NominalRangesHz;

    // Drum devices in slot order: kick, snare, hi-hat and cymbals.
    private static readonly Device[] DrumDevices =
        [new(Instrument.Hdd, 1), new(Instrument.Hdd, 2), new(Instrument.Hdd, 3)];
    private static readonly Device[] VocalDevices = [new(Instrument.Lsm, 1)];
    private static readonly Device[] TrackPool =
    [
        .. Enumerable.Range(1, 12).Select(number => new Device(Instrument.Fdd, number)),
        .. Enumerable.Range(2, 3).Select(number => new Device(Instrument.Lsm, number)),
        new(Instrument.Lsm, 1),
    ];

    // General MIDI programs (0-based): Choir Aahs, Voice Oohs, Synth Voice, Lead 6 (voice).
    private static readonly HashSet<int> VocalPrograms = [52, 53, 54, 85];

    public PerformancePlan Arrange(Song song, IReadOnlyList<TrackOverride> overrides)
    {
        var assignments = Assign(song, overrides);
        var notes = new List<PlanNote>();
        var omissions = new List<Omission>();
        var hits = new List<(PlanNote Note, int Velocity, int Track)>();

        foreach (SongTrack track in song.Tracks)
        {
            if (!assignments.TryGetValue(track.Index, out TrackAssignment? assignment))
            {
                omissions.AddRange(track.Notes.Select(note =>
                    new Omission(note.SourceId, track.Index, OmissionReason.TrackWithoutDevice)));
                continue;
            }
            if (assignment.Parts.All(part => part.Count == 0))
                omissions.AddRange(track.Notes.Select(note =>
                    new Omission(note.SourceId, track.Index, OmissionReason.TrackSkipped)));
            else if (assignment.Voice == Voice.Hit)
                CollectHits(track, assignment.Parts, hits, omissions);
            else
                PlaceTones(track, assignment.Parts, notes, omissions);
        }

        ResolveSimultaneousHits(hits, notes, omissions);
        return new PerformancePlan(Id,
            assignments.Values.OrderBy(assignment => assignment.Track).ToList(),
            notes.OrderBy(note => note.StartS).ThenBy(note => note.Device.Instrument)
                .ThenBy(note => note.Device.Number).ToList(),
            omissions.OrderBy(omission => omission.SourceId).ToList());
    }

    private static Dictionary<int, TrackAssignment> Assign(Song song, IReadOnlyList<TrackOverride> overrides)
    {
        var result = new Dictionary<int, TrackAssignment>();
        var taken = new HashSet<Device>();
        foreach (TrackOverride manual in overrides)
        {
            SongTrack track = song.Tracks.ElementAtOrDefault(manual.Track)
                ?? throw new ArgumentException($"W utworze nie ma ścieżki numer {manual.Track}. Wczytaj plik MIDI ponownie.");
            if (result.ContainsKey(track.Index))
                throw new ArgumentException($"Ścieżka {track.Name} ma dwa przypisania. Zostaw jedno.");
            // An empty part in the middle stays (part 2 may be left out), trailing ones are dropped.
            var parts = manual.Parts.Reverse().SkipWhile(part => part.Count == 0).Reverse().ToList();
            var chosen = parts.SelectMany(part => part).ToList();
            if (track.IsDrums && chosen.Any(device => device.Instrument != Instrument.Hdd))
                throw new ArgumentException($"Perkusja ({track.Name}) gra tylko na HDD. Wybierz dla niej HDD.");
            if (!track.IsDrums && chosen.Any(device => device.Instrument == Instrument.Hdd))
                throw new ArgumentException($"HDD grają tylko perkusję. Wybierz FDD albo LSM dla ścieżki {track.Name}.");
            if (track.IsDrums && parts.Count > NoteParts.DrumParts)
                throw new ArgumentException($"Perkusja ({track.Name}) ma tylko trzy części: stopę, werbel i talerze. Usuń pozostałe.");
            if (chosen.Distinct().Count() != chosen.Count)
                throw new ArgumentException($"Ścieżka {track.Name} ma to samo urządzenie dwa razy. Zostaw je w jednej części.");
            foreach (Device device in chosen)
                if (!taken.Add(device))
                    throw new ArgumentException($"{device} jest przypisane do dwóch ścieżek. Zostaw je w jednej.");
            result[track.Index] = new TrackAssignment(track.Index, parts,
                track.IsDrums ? Voice.Hit : Voice.Tone, chosen.Count == 0 ? "skipped" : "manual");
        }

        var open = song.Tracks.Where(track => track.Notes.Count > 0 && !result.ContainsKey(track.Index)).ToList();

        // Parts keep their positions: with HDD 1 taken by hand the kick is left out, the snare stays on HDD 2.
        var drumParts = DrumDevices
            .Select(device => (IReadOnlyList<Device>)(taken.Contains(device) ? [] : [device])).ToList();
        foreach (SongTrack drums in open.Where(track => track.IsDrums))
            if (drumParts.Any(part => part.Count > 0))
                result[drums.Index] = new TrackAssignment(drums.Index, drumParts, Voice.Hit, "drums");
        taken.UnionWith(drumParts.SelectMany(part => part));

        var vocalDevices = VocalDevices.Where(device => !taken.Contains(device)).ToList();
        SongTrack? vocal = open.Where(track => !track.IsDrums && IsVocal(track))
            .OrderByDescending(track => track.Notes.Count).ThenBy(track => track.Index).FirstOrDefault();
        if (vocal is not null && vocalDevices.Count > 0)
        {
            result[vocal.Index] = new TrackAssignment(vocal.Index, [vocalDevices], Voice.Tone, "vocal");
            taken.UnionWith(vocalDevices);
        }

        var pool = new Queue<Device>(TrackPool.Where(device => !taken.Contains(device)));
        foreach (SongTrack track in open.Where(track => !track.IsDrums && !result.ContainsKey(track.Index))
                     .OrderByDescending(track => track.Notes.Count).ThenBy(track => track.Index))
            if (pool.TryDequeue(out Device? device))
                result[track.Index] = new TrackAssignment(track.Index, [[device]], Voice.Tone, "busiest");
        return result;
    }

    private static bool IsVocal(SongTrack track) =>
        track.Program is int program && VocalPrograms.Contains(program) || VocalName().IsMatch(track.Name);

    [GeneratedRegex(@"\b(vocals?|vox|voice|lead|choir)\b", RegexOptions.IgnoreCase)]
    private static partial Regex VocalName();

    private static void PlaceTones(SongTrack track, IReadOnlyList<IReadOnlyList<Device>> parts,
        List<PlanNote> notes, List<Omission> omissions)
    {
        var lines = parts.Select(_ => new List<SongNote>()).ToArray();
        foreach (IReadOnlyList<SongNote> chord in NoteParts.Chords(track))
            for (int index = 0; index < chord.Count; index++)
            {
                if (index < parts.Count && parts[index].Count > 0) lines[index].Add(chord[index]);
                else omissions.Add(new Omission(chord[index].SourceId, track.Index, OmissionReason.ChordReduced));
            }

        for (int part = 0; part < parts.Count; part++)
            foreach (var (note, length, shortened) in OneAtATime(lines[part]))
            {
                // Every device of the part plays the note in its own range; one omission if none can.
                double frequency = 440 * Math.Pow(2, (note.Key - 69) / 12.0);
                bool placed = false;
                foreach (Device device in parts[part])
                {
                    if (OctaveShift(frequency, NominalRangesHz[device.Instrument]) is not int shift) continue;
                    notes.Add(new PlanNote(note.SourceId, device, Voice.Tone, note.StartS, length,
                        frequency * Math.Pow(2, shift), shift, 0, shortened));
                    placed = true;
                }
                if (!placed) omissions.Add(new Omission(note.SourceId, track.Index, OmissionReason.OutOfRange));
            }
    }

    // One device plays one note at a time: a note still sounding when the next note of its
    // part starts is cut there.
    private static List<(SongNote Note, double LengthS, bool Shortened)> OneAtATime(List<SongNote> part) =>
        part.Select((note, index) =>
        {
            double end = note.StartS + note.LengthS;
            if (index + 1 < part.Count && part[index + 1].StartS < end)
                return (note, part[index + 1].StartS - note.StartS, true);
            return (note, note.LengthS, false);
        }).ToList();

    // The smallest whole-octave shift that brings the frequency into the range, or null.
    public static int? OctaveShift(double frequencyHz, (double Min, double Max) range)
    {
        const double tolerance = 1e-9;
        int shift = 0;
        if (frequencyHz < range.Min - tolerance)
            shift = (int)Math.Ceiling(Math.Log2(range.Min / frequencyHz) - tolerance);
        else if (frequencyHz > range.Max + tolerance)
            shift = -(int)Math.Ceiling(Math.Log2(frequencyHz / range.Max) - tolerance);
        double shifted = frequencyHz * Math.Pow(2, shift);
        return shifted >= range.Min - tolerance && shifted <= range.Max + tolerance ? shift : null;
    }

    // Kick to the first drum device, snare to the second, hi-hat and cymbals to the third.
    // Every HDD of a drum part hits.
    private static void CollectHits(SongTrack track, IReadOnlyList<IReadOnlyList<Device>> parts,
        List<(PlanNote, int, int)> hits, List<Omission> omissions)
    {
        foreach (SongNote note in track.Notes)
        {
            int slot = NoteParts.DrumPart(note.Key) - 1;
            if (slot < 0 || slot >= parts.Count || parts[slot].Count == 0)
            {
                omissions.Add(new Omission(note.SourceId, track.Index, OmissionReason.DrumSoundUnmapped));
                continue;
            }
            int strength = Math.Clamp((int)Math.Round(note.Velocity * 10 / 127.0), 1, 10);
            foreach (Device device in parts[slot])
                hits.Add((new PlanNote(note.SourceId, device, Voice.Hit, note.StartS, 0, 0, 0, strength, false),
                    note.Velocity, track.Index));
        }
    }

    // An HDD gives one thud at a time: of hits at the same moment the loudest stays. A doubled
    // drum sound lost on one HDD but played on another is played, so it gets no omission.
    private static void ResolveSimultaneousHits(List<(PlanNote Note, int Velocity, int Track)> hits,
        List<PlanNote> notes, List<Omission> omissions)
    {
        var played = new HashSet<int>();
        var lost = new Dictionary<int, int>();
        foreach (var moment in hits.GroupBy(hit => (hit.Note.Device, NoteParts.Microseconds(hit.Note.StartS))))
        {
            var ordered = moment.OrderByDescending(hit => hit.Velocity).ThenBy(hit => hit.Note.SourceId).ToList();
            notes.Add(ordered[0].Note);
            played.Add(ordered[0].Note.SourceId);
            foreach (var hit in ordered.Skip(1)) lost.TryAdd(hit.Note.SourceId, hit.Track);
        }
        omissions.AddRange(lost.Where(entry => !played.Contains(entry.Key))
            .Select(entry => new Omission(entry.Key, entry.Value, OmissionReason.SimultaneousHit)));
    }
}
