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

    [Fact]
    public void PlanNamesTheArrangerVariantAndVersion()
    {
        PerformancePlan plan = _arranger.Arrange(SongOf(Track(0, "Piano", Note(60, 0))), []);

        Assert.Equal(new ArrangerId("A", 1), plan.Arranger);
        Assert.Equal("A v1", plan.Arranger.ToString());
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
        // E4 330 Hz sung: LSM 1 plays it an octave down, HDD 4 (up to 500 Hz) as written.
        SongNote sung = Note(64, 0);
        PerformancePlan plan = _arranger.Arrange(SongOf(Track(0, "Lead Vocal", sung)), []);

        PlanNote lsm = plan.Notes.Single(note => note.Device.ToString() == "LSM 1");
        PlanNote hdd = plan.Notes.Single(note => note.Device.ToString() == "HDD 4");
        Assert.Equal(-1, lsm.OctaveShift);
        Assert.Equal(0, hdd.OctaveShift);
    }

    [Fact]
    public void VocalTrackIsDoubledOnLsm1AndHdd4()
    {
        SongNote sung = Note(64, 0);
        PerformancePlan plan = _arranger.Arrange(SongOf(Track(0, "Melody", Note(52, 0), Note(53, 1)),
            Track(1, "Lead Vocal", sung)), []);

        Assert.Equal("vocal", plan.Assignments[1].Rule);
        var doubled = plan.Notes.Where(note => note.SourceId == sung.SourceId).Select(note => note.Device.ToString());
        Assert.Equal(["LSM 1", "HDD 4"], doubled);
        Assert.Equal([Fdd1], plan.Assignments[0].Devices);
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

        Assert.Equal(Fdd1, plan.Assignments.Single(assignment => assignment.Track == 16).Devices[0]);
        Assert.Equal("LSM 1", plan.Assignments.Single(assignment => assignment.Track == 1).Devices[0].ToString());
        Assert.DoesNotContain(plan.Assignments, assignment => assignment.Track == 0);
        Assert.Equal(OmissionReason.TrackWithoutDevice, Assert.Single(plan.Omissions).Reason);
    }

    [Fact]
    public void ManualOverrideTakesItsDeviceBeforeTheRules()
    {
        Song song = SongOf(Track(0, "Busy", Note(60, 0), Note(60, 1)), Track(1, "Quiet", Note(60, 0)));
        PerformancePlan plan = _arranger.Arrange(song, [new TrackOverride(1, [Fdd1])]);

        Assert.Equal(("manual", Fdd1), (plan.Assignments[1].Rule, plan.Assignments[1].Devices[0]));
        Assert.Equal(new Device(Instrument.Fdd, 2), plan.Assignments[0].Devices[0]);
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
            _arranger.Arrange(song, [new TrackOverride(0, [Fdd1]), new TrackOverride(1, [Fdd1])]));
        Assert.Throws<ArgumentException>(() => _arranger.Arrange(song, [new TrackOverride(2, [Fdd1])]));
        Assert.Throws<ArgumentException>(() => _arranger.Arrange(song, [new TrackOverride(5, [Fdd1])]));
        Assert.Throws<ArgumentException>(() => _arranger.Arrange(song, [new TrackOverride(0, [Fdd1, Fdd1])]));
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
