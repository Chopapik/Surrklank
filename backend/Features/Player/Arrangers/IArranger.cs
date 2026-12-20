using Surrklank.Features.Player.Midi;
using Surrklank.Features.Player.Plan;

namespace Surrklank.Features.Player.Arrangers;

// The allocation algorithm: song in, plan out. Each arranger has a thesis variant letter
// (A rigid rules, B nominal ranges, C measured profiles) and a rule version, so swapping
// one never touches MIDI reading, upload or playback.
public interface IArranger
{
    ArrangerId Id { get; }

    // Overrides: tracks the user mapped by hand; an empty device list skips the track.
    PerformancePlan Arrange(Song song, IReadOnlyList<TrackOverride> overrides);
}

public sealed record TrackOverride(int Track, IReadOnlyList<Device> Devices);
