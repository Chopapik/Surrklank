namespace Surrklank.Features.Connection;

// Text for an ESP32 reply that the feature sending the command has no message of its own for.
public static class DeviceReply
{
    public static string Explain(string reply) => reply == "ERR COMMAND"
        ? "To firmware nie zna tego polecenia. Wgraj aktualne firmware w widoku Serwis."
        : $"ESP32 nie wykonał polecenia i odpowiedział „{reply}”. Kliknij „Rozłącz”, potem „Połącz” i spróbuj ponownie.";
}
