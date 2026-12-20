using System.Text.Json;
using Surrklank.Features.Player.DTOs;

namespace Surrklank.Tests.Player;

public sealed class PartDevicesConverterTests
{
    private static IReadOnlyList<IReadOnlyList<string>> Read(string devicesJson) =>
        JsonSerializer.Deserialize<TrackOverrideDto>($$"""{"Track":0,"Devices":{{devicesJson}}}""")!.Devices;

    [Fact]
    public void ReadsListsPerPart() =>
        Assert.Equal([["FDD 1", "LSM 2"], [], ["FDD 3"]], Read("""[["FDD 1","LSM 2"],[],["FDD 3"]]"""));

    [Fact]
    public void ReadsOlderFilesWithOneDeviceOrNullPerPart() =>
        Assert.Equal([["HDD 1"], [], ["HDD 3"]], Read("""["HDD 1",null,"HDD 3"]"""));

    [Fact]
    public void WritesListsPerPart() =>
        Assert.Contains("""[["FDD 1","LSM 2"],[]]""",
            JsonSerializer.Serialize(new TrackOverrideDto(0, [["FDD 1", "LSM 2"], []])));
}
