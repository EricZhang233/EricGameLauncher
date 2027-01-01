namespace EricGameLauncher;

public class ScannedGame
{
    public string Title { get; set; } = string.Empty;
    public string ExePath { get; set; } = string.Empty;
    public string PlatformBadge { get; set; } = string.Empty;

    [System.Text.Json.Serialization.JsonIgnore]
    public string? ManagerPath { get; set; }

    [System.Text.Json.Serialization.JsonIgnore]
    public string? ItemId { get; set; }
}

public class GamePlatformInfo
{
    public string PlatformName { get; set; } = "";
    public string? DefaultLauncherPath { get; set; }
    public string UrlProtocol { get; set; } = "";
}

internal readonly record struct PlatformRead
{
    public List<ScannedGame>? Games { get; }
    public PlatformError? Error { get; }

    private PlatformRead(List<ScannedGame>? games, PlatformError? error) => (Games, Error) = (games, error);
    public static PlatformRead FromLibrary(List<ScannedGame>? games) =>
        games == null ? PlatformError.NotInstalled : new PlatformRead(games, null);
    public static implicit operator PlatformRead(PlatformError code) =>
        new(null, Enum.IsDefined(code) ? code : PlatformError.Unknown);
    public static implicit operator PlatformRead(List<ScannedGame> games) => FromLibrary(games);
}

internal enum GameValidity { Unknown, Valid, Invalid }
[System.Text.Json.Serialization.JsonConverter(typeof(System.Text.Json.Serialization.JsonStringEnumConverter<PlatformAvailability>))]
internal enum PlatformAvailability { Unknown, Available, Missing, Disabled, Failed }

[Flags]
internal enum PlatformCapabilities
{
    None = 0,
    Scan = 1,
    Manager = 2,
    Executable = 4,
    Libraries = 8,
    Validation = 16,
    Installation = 32,
    Identity = 64,
    CustomLaunch = 128
}

internal sealed record PlatformStatus(string Name, string Option, bool Enabled, int TimeoutSeconds,
    string Capabilities, PlatformAvailability Availability, IReadOnlyList<string> Libraries, string? Error,
    Dictionary<string, string> Options, int Version, IReadOnlyList<PlatformOption> Schema, PlatformError? ErrorCode = null);

public sealed class PlatformSettings
{
    public int Version { get; set; } = 1;
    public bool Enabled { get; set; } = true;
    public int TimeoutSeconds { get; set; } = 120;
    public Dictionary<string, string> Options { get; set; } = new();
}
