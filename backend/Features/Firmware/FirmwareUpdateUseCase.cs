using System.Diagnostics;
using System.Text.Json;
using Surrklank.Features.Atx;
using Surrklank.Features.Connection;
using Surrklank.Features.Firmware.Toolchain;

namespace Surrklank.Features.Firmware;

// Builds the image, flashes it over USB and verifies the running identity over BLE.
public sealed class FirmwareUpdateUseCase(IDeviceConnection connection,
    AtxService atx, IFirmwareToolchain toolchain, FirmwareJobState job)
{
    public async Task ExecuteAsync(IDeviceOperation operation, string port, CancellationToken token)
    {
        // The reservation remains owned by this job through build, flash and verification.
        await atx.PrepareWhileLockedAsync(operation, token);
        await operation.DisconnectAsync();
        job.Record("building");
        var build = await toolchain.BuildAsync(job.GetLogPath(), job.ReportOutput, token);
        job.Record("built", details: new()
        {
            ["bytes"] = build.Image.Length,
            ["sha256"] = build.Digest,
            ["identity"] = build.Identity,
            ["build_seconds"] = build.DurationSeconds
        });
        var overall = Stopwatch.StartNew();
        job.Record("usb_upload");
        await toolchain.UploadUsbAsync(port, job.GetLogPath(), job.ReportOutput, token);
        // The upload target rebuilds and relinks before it flashes, so the
        // image sha changes after BuildAsync. Verify the image that was
        // written, otherwise a successful flash reports an identity mismatch.
        string identity = await toolchain.ReadBuiltIdentityAsync(token);
        double transferSeconds = Math.Round(overall.Elapsed.TotalSeconds, 3);
        job.Record("reconnecting");
        await Task.Delay(1000, token);
        await operation.ConnectAsync(token);
        var verified = await VerifyAsync(operation, identity, token);
        var data = JsonSerializer.Deserialize<Dictionary<string, object?>>(verified.GetRawText())!;
        data["transfer_seconds"] = transferSeconds;
        data["build_seconds"] = build.DurationSeconds;
        data["total_seconds"] = Math.Round(overall.Elapsed.TotalSeconds, 3);
        job.Record("complete", 100, result: data);
    }

    private async Task<JsonElement> VerifyAsync(IDeviceOperation operation, string identity, CancellationToken token)
    {
        var info = await operation.ReadInfoAsync(token);
        if (info.GetProperty("identity").GetString() != identity)
            throw new InvalidOperationException("Na ESP32 działa inne firmware niż właśnie skompilowane. Uruchom ESP32 ponownie i wgraj firmware jeszcze raz.");
        await operation.PingAsync(token);
        connection.SetDevice(info);
        return info;
    }
}
