using System.Buffers.Binary;
using System.Text;
using Surrklank.Features.Player.Plan;

namespace Surrklank.Tests.Player;

public sealed class PlanEncoderTests
{
    private static readonly Device Fdd1 = new(Instrument.Fdd, 1);
    private static readonly Device Hdd2 = new(Instrument.Hdd, 2);

    private static PlanNote Tone(Device device, double start, double length, double hz) =>
        new(0, device, Voice.Tone, start, length, hz, 0, 0, false);

    private static PlanNote Hit(Device device, double start, int strength) =>
        new(0, device, Voice.Hit, start, 0, 0, 0, strength, false);

    private static EncodedPlan Encode(params PlanNote[] notes) =>
        PlanEncoder.Encode(new PerformancePlan(new ArrangerId("A", 1), [], notes, []));

    private static uint StartOf(EncodedPlan plan, int record) =>
        BinaryPrimitives.ReadUInt32LittleEndian(plan.Bytes.AsSpan(PlanEncoder.HeaderSize + PlanEncoder.RecordSize * record));

    private static ushort LengthOf(EncodedPlan plan, int record) =>
        BinaryPrimitives.ReadUInt16LittleEndian(plan.Bytes.AsSpan(PlanEncoder.HeaderSize + PlanEncoder.RecordSize * record + 8));

    [Fact]
    public void Crc32MatchesTheStandardCheckValue() =>
        Assert.Equal(0xCBF43926u, PlanEncoder.Crc32(Encoding.ASCII.GetBytes("123456789")));

    [Fact]
    public void WritesTheHeaderAndRecordsTheFirmwareReads()
    {
        EncodedPlan plan = Encode(Tone(Fdd1, 0.25, 0.5, 110), Hit(Hdd2, 0, 7));

        Assert.Equal(2, plan.Count);
        Assert.Equal(8 + 2 * 12, plan.Bytes.Length);
        Assert.Equal(1, BinaryPrimitives.ReadUInt16LittleEndian(plan.Bytes));
        Assert.Equal(12, BinaryPrimitives.ReadUInt16LittleEndian(plan.Bytes.AsSpan(2)));
        Assert.Equal(2u, BinaryPrimitives.ReadUInt32LittleEndian(plan.Bytes.AsSpan(4)));
        // Sorted by start: the hit at 0 ms comes first.
        Assert.Equal(new byte[] { 0, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0x12, 2 }, plan.Bytes[8..20]);
        Assert.Equal(new byte[] { 250, 0, 0, 0, 0xB0, 0xAD, 0x01, 0x00, 0xF4, 0x01, 0x00, 1 }, plan.Bytes[20..32]);
        Assert.Equal(750, plan.LengthMs);
        Assert.Equal(PlanEncoder.Crc32(plan.Bytes), plan.Crc);
    }

    [Fact]
    public void LegatoNotesStillMeetAfterRounding()
    {
        // 0.1234 + 0.3333 = 0.4567: rounding each length alone would give 123 + 333 = 456 ms.
        EncodedPlan plan = Encode(Tone(Fdd1, 0.1234, 0.3333, 100), Tone(Fdd1, 0.4567, 0.2, 120));

        Assert.Equal(2, plan.Count);
        Assert.Equal(StartOf(plan, 1), StartOf(plan, 0) + LengthOf(plan, 0));
    }

    [Fact]
    public void DropsWhatTheFirmwareWouldRefuse()
    {
        EncodedPlan plan = Encode(
            Tone(Fdd1, 0, 1, 100),
            Tone(Fdd1, 0.5, 1, 120),        // overlaps the first tone on FDD 1
            Tone(Fdd1, 2, 0.0004, 100),     // shorter than 1 ms
            Hit(Hdd2, 3, 5), Hit(Hdd2, 3.0002, 9)); // both on the same millisecond

        Assert.Equal(2, plan.Count);
        Assert.Equal(3, plan.Dropped);
    }

    [Fact]
    public void CutsTonesLongerThanTheEnginesTake()
    {
        EncodedPlan plan = Encode(Tone(Fdd1, 0, 75, 100));

        Assert.Equal(1, plan.Clipped);
        Assert.Equal(PlanEncoder.MaxToneMs, LengthOf(plan, 0));
    }

    [Fact]
    public void RefusesAnEmptyPlan() =>
        Assert.Throws<InvalidOperationException>(() => Encode());
}
