namespace Surrklank.Features.Player.Midi;

// A MIDI file read like a synthesizer reads it: times in seconds after the tempo map.
// SourceId numbers every note of the file once, so the plan can say what happened to it.
public sealed record SongNote(int SourceId, int Key, int Velocity, double StartS, double LengthS);

// One part of the song: the notes of one MIDI channel inside one track chunk, because a
// type 0 file keeps every instrument in one chunk. Program is the General MIDI program
// (0-127) of the channel's first program change, null when the file sets none.
public sealed record SongTrack(int Index, string Name, int Channel, int? Program, IReadOnlyList<SongNote> Notes)
{
    // MIDI channel 10 (index 9) carries General MIDI drums.
    public bool IsDrums => Channel == 9;
}

public sealed record Song(string Name, double LengthS, IReadOnlyList<SongTrack> Tracks);
