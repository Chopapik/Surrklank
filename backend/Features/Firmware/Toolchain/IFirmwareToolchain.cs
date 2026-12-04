using Surrklank.Features.Firmware.DTOs;

namespace Surrklank.Features.Firmware.Toolchain;

public interface IFirmwareToolchain
{
    Task<IReadOnlyList<SerialPortDto>> ListPortsAsync(CancellationToken cancellationToken);
    Task<FirmwareBuild> BuildAsync(string logPath, Action<string> reportOutput, CancellationToken cancellationToken);
    // The upload target rebuilds before flashing, so verification must read the
    // identity back from the image that was actually written.
    Task<string> ReadBuiltIdentityAsync(CancellationToken cancellationToken);
    Task UploadUsbAsync(string port, string logPath, Action<string> reportOutput, CancellationToken cancellationToken);
}
