using System.Text.RegularExpressions;
using Surrklank.Features.Player.Midi;
using Surrklank.Features.Player.Plan;

namespace Surrklank.Features.Player.Arrangers;

// Thesis variant A, rule version 2 (docs/decisions/music-player.md, "Arranger A rules"):
// fixed rules of thumb, no device profiles. Manual overrides take their devices first,
// then drums go to HDD 1-3 as hits, the vocal track goes to LSM 1, and
// every other track takes the next free device of FDD 1-12, LSM 2-4, LSM 1, busiest track
// first. A device plays one note at a time: a chord keeps its highest note (skyline) and a
// note is cut when the next one starts. An HDD only hits, so only drum tracks use it.
public sealed partial class ArrangerA : IArranger
{
    // Raise the version whenever a rule changes, so plans and results name the rules they used.
    // v2: the vocal is no longer doubled on HDD 4, because HDDs play no tones.
    public ArrangerId Id { get; } = new("A", 2);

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
    private static readonly HashSet<int> KickKeys = [35, 36];
    private static readonly HashSet<int> SnareKeys = [37, 38, 39, 40];
    private static readonly HashSet<int> CymbalKeys = [42, 44, 46, 49, 51, 52, 53, 55, 57, 59];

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
            if (assignment.Devices.Count == 0)
                omissions.AddRange(track.Notes.Select(note =>
                    new Omission(note.SourceId, track.Index, OmissionReason.TrackSkipped)));
            else if (assignment.Voice == Voice.Hit)
                CollectHits(track, assignment.Devices, hits, omissions);
            else
                PlaceTones(track, assignment.Devices, notes, omissions);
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
                ?? throw new ArgumentException($"The song has no track {manual.Track}");
            if (result.ContainsKey(track.Index))
                throw new ArgumentException($"Track {track.Name} is mapped twice");
            if (track.IsDrums && manual.Devices.Any(device => device.Instrument != Instrument.Hdd))
                throw new ArgumentException($"Drum track {track.Name} plays only on HDD");
            if (!track.IsDrums && manual.Devices.Any(device => device.Instrument == Instrument.Hdd))
                throw new ArgumentException($"HDD plays only drum hits, not track {track.Name}");
            if (manual.Devices.Distinct().Count() != manual.Devices.Count)
                throw new ArgumentException($"Track {track.Name} lists a device twice");
            foreach (Device device in manual.Devices)
                if (!taken.Add(device))
                    throw new ArgumentException($"{device} is mapped to two tracks");
            result[track.Index] = new TrackAssignment(track.Index, manual.Devices,
                track.IsDrums ? Voice.Hit : Voice.Tone, manual.Devices.Count == 0 ? "skipped" : "manual");
        }

        var open = song.Tracks.Where(track => track.Notes.Count > 0 && !result.ContainsKey(track.Index)).ToList();

        var drumDevices = DrumDevices.Where(device => !taken.Contains(device)).ToList();
        foreach (SongTrack drums in open.Where(track => track.IsDrums))
            if (drumDevices.Count > 0)
                result[drums.Index] = new TrackAssignment(drums.Index, drumDevices, Voice.Hit, "drums");
        taken.UnionWith(drumDevices);

        var vocalDevices = VocalDevices.Where(device => !taken.Contains(device)).ToList();
        SongTrack? vocal = open.Where(track => !track.IsDrums && IsVocal(track))
            .OrderByDescending(track => track.Notes.Count).ThenBy(track => track.Index).FirstOrDefault();
        if (vocal is not null && vocalDevices.Count > 0)
        {
            result[vocal.Index] = new TrackAssignment(vocal.Index, vocalDevices, Voice.Tone, "vocal");
            taken.UnionWith(vocalDevices);
        }

        var pool = new Queue<Device>(TrackPool.Where(device => !taken.Contains(device)));
        foreach (SongTrack track in open.Where(track => !track.IsDrums && !result.ContainsKey(track.Index))
                     .OrderByDescending(track => track.Notes.Count).ThenBy(track => track.Index))
            if (pool.TryDequeue(out Device? device))
                result[track.Index] = new TrackAssignment(track.Index, [device], Voice.Tone, "busiest");
        return result;
    }

    private static bool IsVocal(SongTrack track) =>
        track.Program is int program && VocalPrograms.Contains(program) || VocalName().IsMatch(track.Name);

    [GeneratedRegex(@"\b(vocals?|vox|voice|lead|choir)\b", RegexOptions.IgnoreCase)]
    private static partial Regex VocalName();

    private static void PlaceTones(SongTrack track, IReadOnlyList<Device> devices, List<PlanNote> notes,
        List<Omission> omissions)
    {
        foreach (var (note, length, shortened) in Skyline(track, omissions))
        {
            double frequency = 440 * Math.Pow(2, (note.Key - 69) / 12.0);
            bool placed = false;
            foreach (Device device in devices)
            {
                if (OctaveShift(frequency, NominalRangesHz[device.Instrument]) is not int shift) continue;
                notes.Add(new PlanNote(note.SourceId, device, Voice.Tone, note.StartS, length,
                    frequency * Math.Pow(2, shift), shift, 0, shortened));
                placed = true;
            }
            if (!placed) omissions.Add(new Omission(note.SourceId, track.Index, OmissionReason.OutOfRange));
        }
    }

    // One note at a time: notes starting together keep the highest, and a note still
    // sounding when the next one starts is cut there.
    private static List<(SongNote Note, double LengthS, bool Shortened)> Skyline(SongTrack track,
        List<Omission> omissions)
    {
        var kept = new List<SongNote>();
        foreach (var chord in track.Notes.GroupBy(note => Microseconds(note.StartS)).OrderBy(group => group.Key))
        {
            SongNote top = chord.OrderByDescending(note => note.Key).ThenByDescending(note => note.LengthS).First();
            kept.Add(top);
            omissions.AddRange(chord.Where(note => note != top)
                .Select(note => new Omission(note.SourceId, track.Index, OmissionReason.ChordReduced)));
        }
        return kept.Select((note, index) =>
        {
            double end = note.StartS + note.LengthS;
            if (index + 1 < kept.Count && kept[index + 1].StartS < end)
                return (note, kept[index + 1].StartS - note.StartS, true);
            return (note, note.LengthS, false);
        }).ToList();
    }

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
    private static void CollectHits(SongTrack track, IReadOnlyList<Device> devices,
        List<(PlanNote, int, int)> hits, List<Omission> omissions)
    {
        foreach (SongNote note in track.Notes)
        {
            int slot = KickKeys.Contains(note.Key) ? 0 : SnareKeys.Contains(note.Key) ? 1
                : CymbalKeys.Contains(note.Key) ? 2 : -1;
            if (slot < 0 || slot >= devices.Count)
            {
                omissions.Add(new Omission(note.SourceId, track.Index, OmissionReason.DrumSoundUnmapped));
                continue;
            }
            int strength = Math.Clamp((int)Math.Round(note.Velocity * 10 / 127.0), 1, 10);
            hits.Add((new PlanNote(note.SourceId, devices[slot], Voice.Hit, note.StartS, 0, 0, 0, strength, false),
                note.Velocity, track.Index));
        }
    }

    // An HDD gives one thud at a time: of hits at the same moment the loudest stays.
    private static void ResolveSimultaneousHits(List<(PlanNote Note, int Velocity, int Track)> hits,
        List<PlanNote> notes, List<Omission> omissions)
    {
        foreach (var moment in hits.GroupBy(hit => (hit.Note.Device, Microseconds(hit.Note.StartS))))
        {
            var ordered = moment.OrderByDescending(hit => hit.Velocity).ThenBy(hit => hit.Note.SourceId).ToList();
            notes.Add(ordered[0].Note);
            omissions.AddRange(ordered.Skip(1)
                .Select(hit => new Omission(hit.Note.SourceId, hit.Track, OmissionReason.SimultaneousHit)));
        }
    }

    private static long Microseconds(double seconds) => (long)Math.Round(seconds * 1_000_000);
}
