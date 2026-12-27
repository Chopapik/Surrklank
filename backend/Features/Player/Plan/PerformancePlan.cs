using System.Text.RegularExpressions;

namespace Surrklank.Features.Player.Plan;

public enum Instrument { Fdd, Lsm, Hdd }

// One physical device of the ensemble, written "FDD 3", "LSM 1" or "HDD 4" in the API.
public sealed partial record Device(Instrument Instrument, int Number)
{
    public static readonly IReadOnlyDictionary<Instrument, int> Counts = new Dictionary<Instrument, int>
    {
        [Instrument.Fdd] = 12,
        [Instrument.Lsm] = 4,
        [Instrument.Hdd] = 8,
    };

    public override string ToString() => $"{Instrument.ToString().ToUpperInvariant()} {Number}";

    public static Device Parse(string text)
    {
        Match match = DevicePattern().Match(text);
        if (!match.Success || !Enum.TryParse(match.Groups[1].Value, true, out Instrument instrument))
            throw new FormatException($"Nieznane urządzenie „{text}”. Dostępne są FDD 1–12, LSM 1–4 i HDD 1–8.");
        int number = int.Parse(match.Groups[2].Value);
        if (number < 1 || number > Counts[instrument])
            throw new FormatException($"Nie ma urządzenia „{text}”. Dostępne są FDD 1–12, LSM 1–4 i HDD 1–8.");
        return new Device(instrument, number);
    }

    [GeneratedRegex(@"^\s*(FDD|LSM|HDD)\s*(\d{1,2})\s*$", RegexOptions.IgnoreCase)]
    private static partial Regex DevicePattern();
}

// Tone: a pitch held for the note length. Hit: one HDD thud, strength 1-10 tenths of the
// drive's push time.
public enum Voice { Tone, Hit }

// Why a source note has no realization in the plan.
public enum OmissionReason
{
    // Every device was already taken by other tracks.
    TrackWithoutDevice,
    // The user mapped the track to no device.
    TrackSkipped,
    // A chord note whose part has no device (one device keeps only the highest note).
    ChordReduced,
    // No whole-octave shift brings the pitch into the device range.
    OutOfRange,
    // A drum sound without a device in the drum map.
    DrumSoundUnmapped,
    // Another hit on the same HDD at the same moment was louder.
    SimultaneousHit,
}

// A realization of source note SourceId on one device. FrequencyHz is 0 for hits.
// Shortened: the note was cut when the next note of the same device started.
public sealed record PlanNote(int SourceId, Device Device, Voice Voice, double StartS, double LengthS,
    double FrequencyHz, int OctaveShift, int Strength, bool Shortened);

public sealed record Omission(int SourceId, int Track, OmissionReason Reason);

// Rule: the arranger rule that chose the devices ("drums", "vocal", "busiest", "manual", ...).
// Parts are positional (NoteParts): part N lists the devices that play it; empty leaves it out.
public sealed record TrackAssignment(int Track, IReadOnlyList<IReadOnlyList<Device>> Parts, Voice Voice, string Rule);

// Variant and version are kept apart, so thesis results can be grouped by variant
// without parsing a name ("A v1", "A v2", "B v1").
public sealed record ArrangerId(string Variant, int Version)
{
    public override string ToString() => $"{Variant} v{Version}";
}

// The arranger's output. Provenance: every source note either has PlanNotes (one per device
// that plays it, several when its part is doubled) or exactly one Omission.
public sealed record PerformancePlan(ArrangerId Arranger, IReadOnlyList<TrackAssignment> Assignments,
    IReadOnlyList<PlanNote> Notes, IReadOnlyList<Omission> Omissions);
