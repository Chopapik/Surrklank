namespace Surrklank.Shared.Http;

public static class LocalOrigin
{
    public const string Refused = "Aplikacja przyjmuje polecenia tylko ze swojej strony. Otwórz http://127.0.0.1:5173 na tym komputerze.";

    public static bool IsAllowed(HttpRequest request) =>
        !request.Headers.TryGetValue("Origin", out var origin) ||
        origin.Count == 1 && origin[0] == $"{request.Scheme}://{request.Host}";
}
