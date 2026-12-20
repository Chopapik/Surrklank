using Surrklank.Features.Player.Midi;
using Surrklank.Features.Player.Plan;

namespace Surrklank.Features.Player.Arrangers;

// The allocation algorithm: song in, plan out. Each arranger has a thesis variant letter
// (A rigid rules, B nominal ranges, C measured profiles) and a rule version, so swapping
// one never touches MIDI reading, upload or playback.
public interface IArranger
{
    ArrangerId Id { get; }

    // The pitch range of each instrument the arranger fits notes into (octave shifts),
    // shown in the UI, so the page always shows the ranges of the arranger that made the plan.
    IReadOnlyDictionary<Instrument, (double Min, double Max)> RangesHz { get; }

    // Overrides: tracks the user mapped by hand; an empty device list skips the track.
    PerformancePlan Arrange(Song song, IReadOnlyList<TrackOverride> overrides);
}

// Parts are positional (NoteParts): part N lists the devices that play it, all of them at once;
// an empty list leaves that part out.
public sealed record TrackOverride(int Track, IReadOnlyList<IReadOnlyList<Device>> Parts);
