namespace Surrklank.Features.Connection;

public sealed class DeviceBusyException(string? operation)
    : InvalidOperationException(operation switch
    {
        "firmware_update" => "Trwa aktualizacja firmware. Poczekaj, aż się skończy, i spróbuj ponownie.",
        "laboratory" or "laboratory_device" => "Napędy FDD pracują. Zatrzymaj je, poczekaj, aż się zaparkują, i spróbuj ponownie.",
        "laboratory_preparation" => "Napędy FDD już przygotowują się do startu. Poczekaj chwilę albo je zatrzymaj.",
        "player_upload" => "Trwa wysyłanie utworu do ESP32. Poczekaj, aż się skończy, i spróbuj ponownie.",
        "connect" or "discovery" => "Trwa łączenie z ESP32. Poczekaj chwilę i spróbuj ponownie.",
        _ => "ESP32 wykonuje inne polecenie. Poczekaj chwilę i spróbuj ponownie.",
    })
{
    public string? Operation { get; } = operation;
}
