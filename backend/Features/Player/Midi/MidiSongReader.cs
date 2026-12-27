using Melanchall.DryWetMidi.Common;
using Melanchall.DryWetMidi.Core;
using Melanchall.DryWetMidi.Interaction;

namespace Surrklank.Features.Player.Midi;

// Reads a standard MIDI file (type 0 or 1) into a Song with DryWetMIDI. Tempo changes are
// applied through the file's tempo map, so a note's time in seconds matches what a
// synthesizer would play.
public static class MidiSongReader
{
    public static Song Read(Stream stream, string name)
    {
        MidiFile file;
        try
        {
            file = MidiFile.Read(stream);
        }
        catch (MidiException ex)
        {
            throw new InvalidDataException("Tego pliku nie da się odczytać jako MIDI. Wybierz inny plik .mid albo zapisz go ponownie w programie muzycznym.", ex);
        }

        TempoMap tempo = file.GetTempoMap();
        var tracks = new List<SongTrack>();
        int sourceId = 0;
        foreach (var (chunk, chunkIndex) in file.GetTrackChunks().Select((chunk, index) => (chunk, index)))
        {
            string chunkName = chunk.Events.OfType<SequenceTrackNameEvent>().FirstOrDefault()?.Text?.Trim() ?? "";
            var programs = chunk.Events.OfType<ProgramChangeEvent>()
                .GroupBy(change => (int)change.Channel)
                .ToDictionary(group => group.Key, group => (int)group.First().ProgramNumber);
            var byChannel = chunk.GetNotes().GroupBy(note => (int)note.Channel).OrderBy(group => group.Key).ToList();
            foreach (var channel in byChannel)
            {
                var notes = channel.OrderBy(note => note.Time).ThenByDescending(note => (int)note.NoteNumber)
                    .Select(note => new SongNote(sourceId++, note.NoteNumber, note.Velocity,
                        Seconds(note.Time, tempo), Seconds(note.EndTime, tempo) - Seconds(note.Time, tempo)))
                    .ToList();
                string label = chunkName.Length > 0 ? chunkName : $"Track {chunkIndex + 1}";
                if (byChannel.Count > 1) label += $" (channel {channel.Key + 1})";
                tracks.Add(new SongTrack(tracks.Count, label, channel.Key,
                    programs.TryGetValue(channel.Key, out int program) ? program : null, notes));
            }
        }

        double length = tracks.SelectMany(track => track.Notes).Select(note => note.StartS + note.LengthS)
            .DefaultIfEmpty(0).Max();
        return new Song(name, length, tracks);
    }

    private static double Seconds(long ticks, TempoMap tempo) =>
        TimeConverter.ConvertTo<MetricTimeSpan>(ticks, tempo).TotalMicroseconds / 1_000_000.0;
}
