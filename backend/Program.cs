using Surrklank.Features.Laboratory;
using System.Text.Json;
using Surrklank.Features.Application;
using Surrklank.Features.Atx;
using Surrklank.Features.Connection;
using Surrklank.Features.Diagnostics;
using Surrklank.Features.Drives;
using Surrklank.Features.Hdd;
using Surrklank.Features.Lsm;
using Surrklank.Features.Player;
using Surrklank.Features.Player.Arrangers;
using Surrklank.Features.Service;
using Surrklank.Features.Firmware;
using Surrklank.Features.Firmware.Toolchain;
using Surrklank.Features.Firmware.Transport;

var builder = WebApplication.CreateBuilder(new WebApplicationOptions
{
    Args = args,
    WebRootPath = "../frontend/dist",
});
builder.WebHost.UseUrls(Environment.GetEnvironmentVariable("ASPNETCORE_URLS") ?? "http://127.0.0.1:5173");
builder.Services.AddControllers().AddJsonOptions(options =>
    options.JsonSerializerOptions.PropertyNamingPolicy = JsonNamingPolicy.SnakeCaseLower);
builder.Services.AddSingleton<StateService>();
builder.Services.AddSingleton<LaboratoryState>();
builder.Services.AddSingleton<PlayLaboratoryBatchUseCase>();
builder.Services.AddSingleton<LaboratoryService>();
builder.Services.AddSingleton<BleConnectionService>();
builder.Services.AddSingleton<IDeviceConnection>(provider => provider.GetRequiredService<BleConnectionService>());
builder.Services.AddSingleton<BleOtaService>();
builder.Services.AddSingleton<AtxService>();
builder.Services.AddSingleton<DrivesService>();
builder.Services.AddSingleton<DiagnosticsService>();
builder.Services.AddSingleton<ServiceBenchService>();
builder.Services.AddSingleton<LsmService>();
builder.Services.AddSingleton<HddService>();
builder.Services.AddSingleton<IArranger, ArrangerA>();
builder.Services.AddSingleton<PlayerService>();
builder.Services.AddSingleton<PlayerDeviceService>();
builder.Services.AddSingleton<FirmwareJobState>();
builder.Services.AddSingleton<IFirmwareToolchain, PlatformIoToolchain>();
builder.Services.AddSingleton<FirmwareUpdateUseCase>();
builder.Services.AddSingleton<FirmwareService>();
builder.Services.AddSingleton<ApplicationStateService>();
builder.Services.AddHostedService(provider => provider.GetRequiredService<BleConnectionService>());
builder.Services.AddHostedService(provider => provider.GetRequiredService<FirmwareService>());
builder.Services.AddHostedService(provider => provider.GetRequiredService<ServiceBenchService>());
builder.Services.AddHostedService(provider => provider.GetRequiredService<LsmService>());
builder.Services.AddHostedService(provider => provider.GetRequiredService<HddService>());
builder.Services.AddHostedService(provider => provider.GetRequiredService<PlayerDeviceService>());
var app = builder.Build();
app.UseWebSockets();
app.UseDefaultFiles();
app.UseStaticFiles(new StaticFileOptions
{
    // index.html names the hashed scripts; a cached copy keeps running an old page after a rebuild.
    OnPrepareResponse = file =>
    {
        if (file.File.Name == "index.html")
            file.Context.Response.Headers.CacheControl = "no-cache";
    },
});
app.MapControllers();
app.Run();
