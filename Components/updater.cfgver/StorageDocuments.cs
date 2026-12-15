using YamlDotNet.Serialization;

namespace updater.cfgver;

internal static class StorageDocuments
{
    internal const string SettingsFile = "settings.yaml";
    internal const string ItemsFile = "items.yaml";
    private static readonly string[] SettingNames =
        ["launchMode", "closeAfterLaunch", "quickStart", "iconSize", "updateChannel", "window", "githubToken", "appIconPath", "appTitle", "language"];
    private static readonly IDeserializer Yaml = new DeserializerBuilder()
        .WithDuplicateKeyChecking().WithMaximumRecursion(64).Build();

    internal static bool HasFiles(string directory) => HasSplitFiles(directory)
        || File.Exists(Path.Combine(directory, "config.yaml")) || File.Exists(Path.Combine(directory, "config.json"));

    internal static bool HasSplitFiles(string directory) => File.Exists(Path.Combine(directory, SettingsFile))
        || File.Exists(Path.Combine(directory, ItemsFile));

    internal static bool IsUsable(string directory, int version)
    {
        string settings = Path.Combine(directory, SettingsFile);
        string items = Path.Combine(directory, ItemsFile);
        try
        {
            bool hasSettings = File.Exists(settings);
            bool hasItems = File.Exists(items);
            return (hasSettings || hasItems)
                && (!hasSettings || ValidateSettings(ReadYaml(settings)))
                && (!hasItems || ValidateItems(ReadYaml(items), version));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException
            or YamlDotNet.Core.YamlException or FormatException or OverflowException or InvalidCastException)
        {
            return false;
        }
    }

    private static bool ValidateSettings(Dictionary<object, object> settings)
    {
        if (!SettingNames.Any(settings.ContainsKey)) return false;
        foreach (string key in SettingNames)
        {
            if (!settings.TryGetValue(key, out var value)) continue;
            if (key == "window")
            {
                if (value is not Dictionary<object, object> bounds) return false;
                foreach (string coordinate in new[] { "x", "y", "width", "height" })
                    if (bounds.TryGetValue(coordinate, out var raw) && !int.TryParse(raw?.ToString(), out _)) return false;
            }
            else if (value is Dictionary<object, object> or List<object>) return false;
            else if (key is "closeAfterLaunch" or "quickStart" && !bool.TryParse(value?.ToString(), out _)) return false;
        }
        return true;
    }

    private static bool ValidateItems(Dictionary<object, object> items, int version)
    {
        int found = items.TryGetValue("version", out var raw) ? Convert.ToInt32(raw) : 1;
        if (found != version) return false;
        bool hadList = false;
        foreach (string key in new[] { "items", "recycleBin" })
        {
            if (!items.TryGetValue(key, out var value)) continue;
            hadList = true;
            if (value is not List<object> list) return false;
            foreach (var item in list)
                if (item is not Dictionary<object, object> record
                    || record.GetValueOrDefault("actions") is not Dictionary<object, object> actions
                    || actions.GetValueOrDefault("main") is not Dictionary<object, object>) return false;
        }
        return hadList;
    }

    private static Dictionary<object, object> ReadYaml(string path)
    {
        var file = new FileInfo(path);
        if (file.Length is <= 0 or > 64 * 1024 * 1024 || file.Attributes.HasFlag(FileAttributes.ReparsePoint))
            throw new InvalidDataException("Invalid configuration file.");
        using var stream = File.OpenRead(path);
        using var reader = new StreamReader(stream);
        return Yaml.Deserialize<Dictionary<object, object>>(reader) ?? throw new InvalidDataException("Empty configuration.");
    }
}
