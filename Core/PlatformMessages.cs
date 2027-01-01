using System.Text.Json;
using System.Text.Json.Serialization;

namespace EricGameLauncher;

[JsonConverter(typeof(JsonStringEnumConverter<PlatformError>))]
public enum PlatformError
{
    Unknown,
    NotInstalled,
    LibraryNotFound,
    AccessDenied,
    ManifestCorrupted,
    UnsupportedVersion,
    Timeout,
    LibraryUnavailable,
    ConfigurationUnavailable,
    InvalidConfiguration
}

internal sealed class PlatformException(PlatformError code, Exception? cause = null) : Exception(code.ToString(), cause)
{
    public PlatformError Code { get; } = Enum.IsDefined(code) ? code : PlatformError.Unknown;
}

internal enum PlatformField
{
    IncludeAddons, Depth, Scale, Profile, Mode, Manifest, Client, Roots
}

internal enum PlatformChoiceId { Auto, Local }

internal static class PlatformMessages
{
    public static PlatformError Classify(Exception error) => error switch
    {
        PlatformException declared => declared.Code,
        TimeoutException => PlatformError.Timeout,
        UnauthorizedAccessException or System.Security.SecurityException => PlatformError.AccessDenied,
        FileNotFoundException or DirectoryNotFoundException or DriveNotFoundException => PlatformError.LibraryNotFound,
        InvalidDataException or JsonException or FormatException or EndOfStreamException => PlatformError.ManifestCorrupted,
        IOException => PlatformError.LibraryUnavailable,
        _ => PlatformError.Unknown
    };

    public static string Error(PlatformPlugin plugin, PlatformError code) =>
        Text.T("PlatformError_" + (Enum.IsDefined(code) ? code : PlatformError.Unknown))
            .Replace("<ptn>", plugin.Name, StringComparison.Ordinal);

    public static string ErrorFor(string platform, PlatformError code) =>
        PlatformPlugins.Find(platform) is { } plugin ? Error(plugin, code) : Text.T("Platform_Unregistered");
}

internal static class PlatformFields
{
    public const string RetiredShortcutsKey = "shortcuts";

    public static string Key(this PlatformField field) => field switch
    {
        PlatformField.IncludeAddons => "include",
        PlatformField.Depth => "depth",
        PlatformField.Scale => "scale",
        PlatformField.Profile => "profile",
        PlatformField.Mode => "mode",
        PlatformField.Manifest => "manifest",
        PlatformField.Client => "client",
        PlatformField.Roots => "roots",
        _ => throw new ArgumentOutOfRangeException(nameof(field))
    };

    public static PlatformOption Describe(PlatformPlugin plugin, PlatformField field)
    {
        var label = new PlatformLabel(plugin, field);
        return field switch
        {
            PlatformField.IncludeAddons => new(field, PlatformOptionType.Boolean, "false", label),
            PlatformField.Depth => new(field, PlatformOptionType.Integer, "2", label, 1, 10),
            PlatformField.Scale => new(field, PlatformOptionType.Number, "1", label, 0, 2),
            PlatformField.Profile => new(field, PlatformOptionType.Text, "", label),
            PlatformField.Mode => new(field, PlatformOptionType.Choice, "auto", label, Choices:
                [new("auto", new(plugin, PlatformChoiceId.Auto)), new("local", new(plugin, PlatformChoiceId.Local))]),
            PlatformField.Manifest => new(field, PlatformOptionType.File, "", label),
            PlatformField.Client => new(field, PlatformOptionType.Folder, "", label),
            PlatformField.Roots => new(field, PlatformOptionType.Folders, "", label),
            _ => throw new ArgumentOutOfRangeException(nameof(field))
        };
    }
}

internal sealed class PlatformLabel
{
    private readonly PlatformPlugin _plugin;
    private readonly string _resource;
    internal PlatformLabel(PlatformPlugin plugin, PlatformField field) =>
        (_plugin, _resource) = (plugin, "PlatformField_" + field);
    internal PlatformLabel(PlatformPlugin plugin, PlatformChoiceId choice) =>
        (_plugin, _resource) = (plugin, "PlatformChoice_" + choice);

    private string Render(string language) => Text.PlatformResource(_resource, language)
        .Replace("<ptn>", _plugin.Name, StringComparison.Ordinal);

    public string Chinese => Render("Zh-CN");
    public string English => Render("EN");
    public string Localized => Render(Text.CurrentLanguage);
    [JsonIgnore]
    public bool Complete => !string.IsNullOrWhiteSpace(Chinese) && !string.IsNullOrWhiteSpace(English);
}
