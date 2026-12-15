using System.Security.Cryptography;
using System.Text;
using System.Reflection;
using YamlDotNet.Serialization;
using YamlDotNet.Serialization.NamingConventions;

namespace updater.cfgver;

internal sealed class MigrationProfile
{
    internal const string ResourceName = "EricGameLauncher.MigrationRules.yaml";
    internal static MigrationProfile Loaded { get; } = Read();

    public MigrationProfile() { }
    public PathHistory StoragePaths { get; set; } = new();
    public List<object> ContentRules { get; set; } = [];

    public sealed class PathHistory
    {
        public string[] GlobalConfig { get; set; } = [];
        public string[] Cache { get; set; } = [];
        public string[] PortableConfig { get; set; } = [];
    }

    private static MigrationProfile Read()
    {
        using var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream(ResourceName)
            ?? throw new InvalidDataException("Migration configuration is missing.");
        using var reader = new StreamReader(stream);
        return new DeserializerBuilder().WithNamingConvention(CamelCaseNamingConvention.Instance)
            .WithDuplicateKeyChecking().Build().Deserialize<MigrationProfile>(reader)
            ?? throw new InvalidDataException("Migration configuration is empty.");
    }
}

internal static class StoragePaths
{
    internal const string LegacySystemMarker = ".egl-legacy-system-data";
    internal const string AnnouncementsFileName = "announcements.read";
    internal const int RestartRequired = 20;
    internal const string ReadyMarker = ".egl-storage-ready";

    internal static IReadOnlyList<string> GlobalHistory { get; } = ResolveHistory(MigrationProfile.Loaded.StoragePaths.GlobalConfig,
        value => Resolve(value, "%ProgramData%", Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData)));

    internal static IReadOnlyList<string> CacheHistory { get; } = ResolveHistory(MigrationProfile.Loaded.StoragePaths.Cache,
        value => Resolve(value, "%TEMP%", Path.GetTempPath()));

    internal static string LatestGlobal => GlobalHistory[^1];
    internal static string LatestCache => CacheHistory[^1];

    internal static IReadOnlyList<string> PortableHistory(string installDirectory)
        => ResolveHistory(MigrationProfile.Loaded.StoragePaths.PortableConfig, value => ResolveRelative(value, installDirectory));

    internal static string StagingDirectory(string destination) => Path.Combine(Path.GetDirectoryName(destination)!,
        ".egl-storage-" + Path.GetFileName(destination) + "-stage");

    internal static bool HasPendingPromotion(string destination)
        => File.Exists(Path.Combine(StagingDirectory(destination), ReadyMarker));

    private static IReadOnlyList<string> ResolveHistory(string[] entries, Func<string, string> resolve)
    {
        if (entries is not { Length: > 0 }) throw new InvalidDataException("Storage path history is empty.");
        return Array.AsReadOnly(entries.Select(resolve).ToArray());
    }

    private static string Resolve(string value, string variable, string root)
    {
        if (!value.StartsWith(variable + "\\", StringComparison.OrdinalIgnoreCase) || string.IsNullOrEmpty(root))
            throw new InvalidDataException("Invalid storage history path.");
        return ResolveRelative(value[(variable.Length + 1)..], root);
    }

    private static string ResolveRelative(string relative, string root)
    {
        if (relative.Split('\\', '/').Any(part => part.Length == 0 || part is "." or ".." || part.Contains(':')))
            throw new InvalidDataException("Invalid storage history path.");
        return Path.GetFullPath(Path.Combine(root, relative.Replace('\\', Path.DirectorySeparatorChar).Replace('/', Path.DirectorySeparatorChar)));
    }

    internal static string LaunchCountsFile(string cache, string data) => Path.Combine(cache, "launch-counts-" + PathKey(data)[..16] + ".json");

    internal static Mutex DataMutex(string path) => new(false, "Local\\EricGameLauncher.Data." + PathKey(path));

    private static string PathKey(string path)
        => Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(Path.GetFullPath(path).ToUpperInvariant())));
}
