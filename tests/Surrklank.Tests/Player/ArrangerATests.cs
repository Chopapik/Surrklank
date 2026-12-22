using Surrklank.Features.Player.Arrangers;
using Surrklank.Features.Player.Midi;
using Surrklank.Features.Player.Plan;

namespace Surrklank.Tests.Player;

public sealed class ArrangerATests
{
    private readonly ArrangerA _arranger = new();
    private int _nextId;

    private SongNote Note(int key, double start, double length = 0.5, int velocity = 100) =>
        new(_nextId++, key, velocity, start, length);

    private static SongTrack Track(int index, string name, params SongNote[] notes) =>
        new(index, name, 0, null, notes);

    private static SongTrack Drums(int index, params SongNote[] notes) => new(index, "Drums", 9, null, notes);

    private static Song SongOf(params SongTrack[] tracks) => new("test", 10, tracks);

    private static readonly Device Fdd1 = new(Instrument.Fdd, 1);
    private static readonly Device Fdd2 = new(Instrument.Fdd, 2);
    private static readonly Device Fdd3 = new(Instrument.Fdd, 3);

    [Fact]
    public void PlanNamesTheArrangerVariantAndVersion()
    {
        PerformancePlan plan = _arranger.Arrange(SongOf(Track(0, "Piano", Note(60, 0))), []);

        Assert.Equal(new ArrangerId("A", 3), plan.Arranger);
        Assert.Equal("A v3", plan.Arranger.ToString());
    }

    [Fact]
    public void ChordKeepsItsHighestNote()
    {
        SongNote low = Note(48, 0), high = Note(55, 0);
        PerformancePlan plan = _arranger.Arrange(SongOf(Track(0, "Piano", low, high)), []);

        PlanNote played = Assert.Single(plan.Notes);
        Assert.Equal(high.SourceId, played.SourceId);
        Omission omitted = Assert.Single(plan.Omissions);
        Assert.Equal((low.SourceId, OmissionReason.ChordReduced), (omitted.SourceId, omitted.Reason));
    }

    [Fact]
    public void SeveralDevicesSplitAChordHighestNoteFirst()
    {
        SongNote low = Note(43, 0), middle = Note(47, 0), high = Note(50, 0);
        PerformancePlan plan = _arranger.Arrange(SongOf(Track(0, "Guitar", low, middle, high)),
            [new TrackOverride(0, [[Fdd1], [Fdd2], [Fdd3]])]);

        Assert.Equal([(high.SourceId, Fdd1), (middle.SourceId, Fdd2), (low.SourceId, Fdd3)],
            plan.Notes.Select(note => (note.SourceId, note.Device)));
        Assert.Empty(plan.Omissions);
    }

    [Fact]
    public void PartWithoutDeviceIsLeftOut()
    {
        SongNote low = Note(43, 0), middle = Note(47, 0), high = Note(50, 0);
        PerformancePlan plan = _arranger.Arrange(SongOf(Track(0, "Guitar", low, middle, high)),
            [new TrackOverride(0, [[Fdd1], [], [Fdd3]])]);

        Assert.Equal([high.SourceId, low.SourceId], plan.Notes.Select(note => note.SourceId));
        Omission omitted = Assert.Single(plan.Omissions);
        Assert.Equal((middle.SourceId, OmissionReason.ChordReduced), (omitted.SourceId, omitted.Reason));
    }

    [Fact]
    public void EveryDeviceOfAPartPlaysIt()
    {
        // Part 1 doubled on FDD 1 and LSM 2, each in its own range (D4 294 Hz); part 2 on FDD 3.
        SongNote high = Note(62, 0), low = Note(43, 0);
        Device lsm2 = new(Instrument.Lsm, 2);
        PerformancePlan plan = _arranger.Arrange(SongOf(Track(0, "Keys", high, low)),
            [new TrackOverride(0, [[Fdd1, lsm2], [Fdd3]])]);

        Assert.Equal([(high.SourceId, Fdd1, -1), (high.SourceId, lsm2, 0), (low.SourceId, Fdd3, 0)],
            plan.Notes.OrderBy(note => note.SourceId == low.SourceId).ThenBy(note => note.Device.Instrument)
                .Select(note => (note.SourceId, note.Device, note.OctaveShift)));
        Assert.Empty(plan.Omissions);
    }

    [Fact]
    public void DoubledDrumPartHitsEveryHddAndAQuieterHitIsOmittedOnce()
    {
        // Cymbals doubled on HDD 3 and HDD 4; a hi-hat and a louder crash at the same moment.
        SongNote hat = Note(42, 0, velocity: 40), crash = Note(49, 0, velocity: 120);
        Device hdd3 = new(Instrument.Hdd, 3), hdd4 = new(Instrument.Hdd, 4);
        PerformancePlan plan = _arranger.Arrange(SongOf(Drums(0, hat, crash)),
            [new TrackOverride(0, [[], [], [hdd3, hdd4]])]);

        Assert.Equal([(crash.SourceId, hdd3), (crash.SourceId, hdd4)],
            plan.Notes.Select(note => (note.SourceId, note.Device)));
        Omission omitted = Assert.Single(plan.Omissions);
        Assert.Equal((hat.SourceId, OmissionReason.SimultaneousHit), (omitted.SourceId, omitted.Reason));
    }

    [Fact]
    public void APartIsCutOnlyByItsOwnNextNote()
    {
        // A held two-note chord, then a melody note on top: device 1 moves on, device 2 keeps ringing.
        SongNote top = Note(50, 0, 2.0), bottom = Note(43, 0, 2.0), melody = Note(52, 1.0, 0.5);
        PerformancePlan plan = _arranger.Arrange(SongOf(Track(0, "Keys", top, bottom, melody)),
            [new TrackOverride(0, [[Fdd1], [Fdd2]])]);

        PlanNote first = plan.Notes.Single(note => note.SourceId == top.SourceId);
        PlanNote second = plan.Notes.Single(note => note.SourceId == bottom.SourceId);
        Assert.Equal((1.0, true), (first.LengthS, first.Shortened));
        Assert.Equal((2.0, false), (second.LengthS, second.Shortened));
        Assert.Equal(Fdd1, plan.Notes.Single(note => note.SourceId == melody.SourceId).Device);
    }

    [Fact]
    public void DrumPartsKeepTheirPositionsAroundAGap()
    {
        SongNote kick = Note(36, 0), snare = Note(38, 0.5);
        PerformancePlan plan = _arranger.Arrange(SongOf(Drums(0, kick, snare)),
            [new TrackOverride(0, [[], [new Device(Instrument.Hdd, 5)]])]);

        PlanNote played = Assert.Single(plan.Notes);
        Assert.Equal((snare.SourceId, "HDD 5"), (played.SourceId, played.Device.ToString()));
        Assert.Equal(OmissionReason.DrumSoundUnmapped, Assert.Single(plan.Omissions).Reason);
    }

    [Fact]
    public void NoteStillSoundingIsCutWhenTheNextStarts()
    {
        PerformancePlan plan = _arranger.Arrange(SongOf(Track(0, "Bass", Note(48, 0, 2.0), Note(50, 0.5, 0.5))), []);

        Assert.Equal(0.5, plan.Notes[0].LengthS, 9);
        Assert.True(plan.Notes[0].Shortened);
        Assert.False(plan.Notes[1].Shortened);
    }

    [Theory]
    [InlineData(57, -1, 110.0)]      // A3 220 Hz, one octave down
    [InlineData(45, 0, 110.0)]       // A2 110 Hz fits FDD 50-200
    [InlineData(28, 1, 82.4069)]     // E1 41.2 Hz, one octave up
    [InlineData(81, -3, 110.0)]      // A5 880 Hz, three octaves down
    public void FddNoteMovesByTheSmallestWholeOctaveShift(int key, int expectedShift, double expectedHz)
    {
        PerformancePlan plan = _arranger.Arrange(SongOf(Track(0, "Synth", Note(key, 0))), []);

        PlanNote played = Assert.Single(plan.Notes);
        Assert.Equal(Fdd1, played.Device);
        Assert.Equal(expectedShift, played.OctaveShift);
        Assert.Equal(expectedHz, played.FrequencyHz, 3);
    }

    [Fact]
    public void NoShiftFitsARangeNarrowerThanAnOctave() =>
        Assert.Null(ArrangerA.OctaveShift(160, (100, 150)));

    [Fact]
    public void DrumSoundsGoToTheirHddAsHits()
    {
        SongNote kick = Note(36, 0, velocity: 127), snare = Note(38, 0.5, velocity: 64),
            hat = Note(42, 1), tom = Note(45, 1.5);
        PerformancePlan plan = _arranger.Arrange(SongOf(Drums(0, kick, snare, hat, tom)), []);

        Assert.All(plan.Notes, note => Assert.Equal(Voice.Hit, note.Voice));
        Assert.Equal([1, 2, 3], plan.Notes.Select(note => note.Device.Number));
        Assert.Equal(10, plan.Notes[0].Strength);
        Assert.Equal(5, plan.Notes[1].Strength);
        Omission omitted = Assert.Single(plan.Omissions);
        Assert.Equal((tom.SourceId, OmissionReason.DrumSoundUnmapped), (omitted.SourceId, omitted.Reason));
    }

    [Fact]
    public void SimultaneousHitsOnOneHddKeepTheLoudest()
    {
        SongNote quiet = Note(42, 0, velocity: 40), loud = Note(49, 0, velocity: 120);
        PerformancePlan plan = _arranger.Arrange(SongOf(Drums(0, quiet, loud)), []);

        Assert.Equal(loud.SourceId, Assert.Single(plan.Notes).SourceId);
        Assert.Equal(OmissionReason.SimultaneousHit, Assert.Single(plan.Omissions).Reason);
    }

    [Fact]
    public void LsmNoteStaysAtOrBelowTheFirmwareLimitOf300Hz()
    {
        // E4 330 Hz sung: LSM 1 plays it an octave down.
        SongNote sung = Note(64, 0);
        PerformancePlan plan = _arranger.Arrange(SongOf(Track(0, "Lead Vocal", sung)), []);

        PlanNote lsm = Assert.Single(plan.Notes);
        Assert.Equal("LSM 1", lsm.Device.ToString());
        Assert.Equal(-1, lsm.OctaveShift);
    }

    [Fact]
    public void VocalTrackGoesToLsm1Only()
    {
        SongNote sung = Note(64, 0);
        PerformancePlan plan = _arranger.Arrange(SongOf(Track(0, "Melody", Note(52, 0), Note(53, 1)),
            Track(1, "Lead Vocal", sung)), []);

        Assert.Equal("vocal", plan.Assignments[1].Rule);
        var played = plan.Notes.Where(note => note.SourceId == sung.SourceId).Select(note => note.Device.ToString());
        Assert.Equal(["LSM 1"], played);
        Assert.Equal([Fdd1], plan.Assignments[0].Parts[0]);
    }

    [Fact]
    public void BusiestTracksTakeDevicesFirstAndTheRestAreLeftOut()
    {
        // 17 tracks, no drums and no vocal: the pool is FDD 1-12, LSM 2-4, LSM 1 (16 devices).
        var tracks = Enumerable.Range(0, 17)
            .Select(index => Track(index, $"Part {index}",
                Enumerable.Range(0, index + 1).Select(step => Note(60, step)).ToArray()))
            .ToArray();
        PerformancePlan plan = _arranger.Arrange(SongOf(tracks), []);

        Assert.Equal(Fdd1, plan.Assignments.Single(assignment => assignment.Track == 16).Parts[0][0]);
        Assert.Equal("LSM 1", plan.Assignments.Single(assignment => assignment.Track == 1).Parts[0][0].ToString());
        Assert.DoesNotContain(plan.Assignments, assignment => assignment.Track == 0);
        Assert.Equal(OmissionReason.TrackWithoutDevice, Assert.Single(plan.Omissions).Reason);
    }

    [Fact]
    public void ManualOverrideTakesItsDeviceBeforeTheRules()
    {
        Song song = SongOf(Track(0, "Busy", Note(60, 0), Note(60, 1)), Track(1, "Quiet", Note(60, 0)));
        PerformancePlan plan = _arranger.Arrange(song, [new TrackOverride(1, [[Fdd1]])]);

        Assert.Equal(("manual", Fdd1), (plan.Assignments[1].Rule, plan.Assignments[1].Parts[0][0]));
        Assert.Equal(new Device(Instrument.Fdd, 2), plan.Assignments[0].Parts[0][0]);
    }

    [Fact]
    public void SkippedTrackOmitsEveryNote()
    {
        PerformancePlan plan = _arranger.Arrange(SongOf(Track(0, "Pad", Note(60, 0), Note(62, 1))),
            [new TrackOverride(0, [])]);

        Assert.Empty(plan.Notes);
        Assert.All(plan.Omissions, omission => Assert.Equal(OmissionReason.TrackSkipped, omission.Reason));
    }

    [Fact]
    public void InvalidOverridesAreRefused()
    {
        Song song = SongOf(Track(0, "A", Note(60, 0)), Track(1, "B", Note(60, 0)), Drums(2, Note(36, 0)));

        Assert.Throws<ArgumentException>(() =>
            _arranger.Arrange(song, [new TrackOverride(0, [[Fdd1]]), new TrackOverride(1, [[Fdd1]])]));
        Assert.Throws<ArgumentException>(() => _arranger.Arrange(song, [new TrackOverride(2, [[Fdd1]])]));
        Assert.Throws<ArgumentException>(() =>
            _arranger.Arrange(song, [new TrackOverride(0, [[new Device(Instrument.Hdd, 4)]])]));
        Assert.Throws<ArgumentException>(() => _arranger.Arrange(song, [new TrackOverride(5, [[Fdd1]])]));
        Assert.Throws<ArgumentException>(() => _arranger.Arrange(song, [new TrackOverride(0, [[Fdd1], [Fdd1]])]));
        Assert.Throws<ArgumentException>(() => _arranger.Arrange(song, [new TrackOverride(2,
            [.. Enumerable.Range(1, 4).Select(number => (IReadOnlyList<Device>)[new Device(Instrument.Hdd, number)])])]));
    }

    [Fact]
    public void EverySourceNoteIsPlayedOrOmittedOnce()
    {
        Song song = SongOf(Track(0, "Piano", Note(48, 0), Note(52, 0), Note(55, 0), Note(60, 1)),
            Track(1, "Vocals", Note(72, 0), Note(74, 0.5)), Drums(2, Note(36, 0), Note(45, 0)));
        PerformancePlan plan = _arranger.Arrange(song, []);

        var played = plan.Notes.Select(note => note.SourceId).ToHashSet();
        var omitted = plan.Omissions.Select(omission => omission.SourceId).ToList();
        Assert.Equal(omitted.Count, omitted.Distinct().Count());
        Assert.Empty(played.Intersect(omitted));
        Assert.Equal(song.Tracks.Sum(track => track.Notes.Count), played.Count + omitted.Count);
    }
}
