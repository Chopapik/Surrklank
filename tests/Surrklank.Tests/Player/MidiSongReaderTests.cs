using Melanchall.DryWetMidi.Common;
using Melanchall.DryWetMidi.Core;
using Surrklank.Features.Player.Midi;

namespace Surrklank.Tests.Player;

public sealed class MidiSongReaderTests
{
    private static NoteOnEvent On(int key, int channel, long delta = 0) =>
        new((SevenBitNumber)key, (SevenBitNumber)100) { Channel = (FourBitNumber)channel, DeltaTime = delta };

    private static NoteOffEvent Off(int key, int channel, long delta) =>
        new((SevenBitNumber)key, (SevenBitNumber)0) { Channel = (FourBitNumber)channel, DeltaTime = delta };

    private static Song ReadBack(MidiFile file, MidiFileFormat format)
    {
        using var stream = new MemoryStream();
        file.Write(stream, format);
        stream.Position = 0;
        return MidiSongReader.Read(stream, "test");
    }

    [Fact]
    public void TempoChangeIsAppliedLikeASynthesizer()
    {
        // Type 1 layout: a tempo track, then the notes. 480 ticks per quarter: the first
        // quarter at 120 BPM (0.5 s), the second at 60 BPM (1 s).
        var tempo = new TrackChunk(new SetTempoEvent(500_000), new SetTempoEvent(1_000_000) { DeltaTime = 480 });
        var melody = new TrackChunk(new SequenceTrackNameEvent("Melody"),
            On(60, 0), Off(60, 0, 480), On(62, 0), Off(62, 0, 480));
        Song song = ReadBack(new MidiFile(tempo, melody) { TimeDivision = new TicksPerQuarterNoteTimeDivision(480) },
            MidiFileFormat.MultiTrack);

        SongTrack track = Assert.Single(song.Tracks);
        Assert.Equal("Melody", track.Name);
        Assert.Equal((0.0, 0.5), (track.Notes[0].StartS, track.Notes[0].LengthS));
        Assert.Equal(0.5, track.Notes[1].StartS, 6);
        Assert.Equal(1.0, track.Notes[1].LengthS, 6);
        Assert.Equal(1.5, song.LengthS, 6);
    }

    [Fact]
    public void OneChunkWithTwoChannelsBecomesTwoTracks()
    {
        // Type 0: every channel in one chunk.
        var chunk = new TrackChunk(
            new ProgramChangeEvent((SevenBitNumber)53) { Channel = (FourBitNumber)0 },
            On(64, 0), On(36, 9), Off(64, 0, 480), Off(36, 9, 0));
        Song song = ReadBack(new MidiFile(chunk) { TimeDivision = new TicksPerQuarterNoteTimeDivision(480) },
            MidiFileFormat.SingleTrack);

        Assert.Equal(2, song.Tracks.Count);
        Assert.Equal(("Track 1 (channel 1)", 53, false), (song.Tracks[0].Name, song.Tracks[0].Program, song.Tracks[0].IsDrums));
        Assert.True(song.Tracks[1].IsDrums);
        Assert.Equal([0, 1], song.Tracks.SelectMany(track => track.Notes).Select(note => note.SourceId).Order());
    }

    [Fact]
    public void GarbageIsRefused()
    {
        using var stream = new MemoryStream("not a midi file"u8.ToArray());
        Assert.Throws<InvalidDataException>(() => MidiSongReader.Read(stream, "bad"));
    }
}
