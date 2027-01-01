using System.Text.RegularExpressions;
using System.Text.Json;

[assembly: EricGameLauncher.RegisterPlatformAttribute<EricGameLauncher.EpicPlatform>(20)]

namespace EricGameLauncher;

internal sealed class EpicPlatform() : ManifestPlatform(EpicPlatform.RegisteredName, "epic", LauncherConstants.EpicProtocol, LauncherConstants.EpicProtocol)
{
    internal const string RegisteredName = "Epic Games";

    public override bool IsManager(string path, string arguments) =>
        string.Equals(Path.GetFileName(path), "EpicGamesLauncher.exe", StringComparison.OrdinalIgnoreCase);

    public override PlatformCapabilities Capabilities => base.Capabilities | PlatformCapabilities.Manager | PlatformCapabilities.Executable;
    public override PlatformAvailability Probe() => EpicGamesHelper.DetectEpicManifestDir() == null ? PlatformAvailability.Missing : PlatformAvailability.Available;
    public override IEnumerable<string> DiscoverLibraries() =>
        EpicGamesHelper.DetectEpicManifestDir() is string root ? [root] : [];

    public override List<ScannedGame> ReadLibrary(string directory, CancellationToken token) =>
        ReadEpic(directory, token);

    public override string? Identity(string path) =>
        path.StartsWith(LauncherConstants.EpicAppsProtocol, StringComparison.OrdinalIgnoreCase)
            ? "Epic:" + Uri.UnescapeDataString(path[LauncherConstants.EpicAppsProtocol.Length..].Split('?', '#')[0]).Split(':').Last().ToUpperInvariant()
            : null;

    public override void ClearCache() => EpicGamesHelper.ClearCache();
    public override bool HandlesExecutable(string path, bool shortcut) => !shortcut && Detect(path) != null;
    public override string? ResolveExecutable(string path) => EpicGamesHelper.GetExecutableFromEpicUrl(path);

    internal static List<ScannedGame> ReadEpic(string directory, CancellationToken token = default)
    {
        var games = new List<ScannedGame>();
        foreach (string file in Directory.GetFiles(directory, "*.item"))
        {
            token.ThrowIfCancellationRequested();
            using var json = JsonDocument.Parse(File.ReadAllText(file));
            string Field(string key) => json.RootElement.TryGetProperty(key, out var value) ? value.GetString() ?? "" : "";
            string app = Field("AppName");
            if (app.Length == 0 || Field("InstallLocation").Length == 0) throw new InvalidDataException(file);
            string ns = Field("CatalogNamespace"), item = Field("CatalogItemId");
            string id = ns.Length > 0 && item.Length > 0 ? ns + ":" + item + ":" + app : app;
            games.Add(new() { Title = Field("DisplayName") is { Length: > 0 } title ? title : app,
                ExePath = LauncherConstants.EpicAppsProtocol + Uri.EscapeDataString(id) + "?action=launch&silent=true", PlatformBadge = EpicPlatform.RegisteredName });
        }
        return games;
    }
}

public static class EpicGamesHelper
{
    private static string? _cachedEpicManifestDir;
    internal static void ClearCache() => _cachedEpicManifestDir = null;

    public static string? DetectEpicManifestDir()
    {
        if (Directory.Exists(_cachedEpicManifestDir)) return _cachedEpicManifestDir;

        string programData = Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData);
        string manifestDir = Path.Combine(programData, "Epic", "EpicGamesLauncher", "Data", "Manifests");

        if (Directory.Exists(manifestDir))
        {
            _cachedEpicManifestDir = manifestDir;
            return manifestDir;
        }
        return null;
    }

    public static string? GetExecutableFromEpicUrl(string url)
    {
        if (string.IsNullOrEmpty(url) || !url.StartsWith(LauncherConstants.EpicAppsProtocol, StringComparison.OrdinalIgnoreCase))
            return null;

        try
        {
            int prefixLen = LauncherConstants.EpicAppsProtocol.Length;
            int queryIndex = url.IndexOf('?');
            string rawId = (queryIndex > prefixLen)
                ? url.Substring(prefixLen, queryIndex - prefixLen)
                : url.Substring(prefixLen);

            if (string.IsNullOrEmpty(rawId)) return null;

            string decodedId = Uri.UnescapeDataString(rawId);
            string appName = decodedId;
            if (decodedId.Contains(':'))
            {
                var parts = decodedId.Split(':');
                if (parts.Length > 0)
                {
                    appName = parts.Last();
                }
            }

            string? manifestDir = DetectEpicManifestDir();
            if (string.IsNullOrEmpty(manifestDir)) return null;

            var manifestFiles = Directory.GetFiles(manifestDir, "*.item");
            foreach (var file in manifestFiles)
            {
                try
                {
                    string content = File.ReadAllText(file);
                    var match = Regex.Match(content, "\"AppName\"\\s*:\\s*\"([^\"]+)\"", RegexOptions.IgnoreCase);
                    if (match.Success && match.Groups[1].Value.Equals(appName, StringComparison.OrdinalIgnoreCase))
                    {
                        return ExtractExePathFromManifest(content);
                    }
                }
                catch (Exception) { }
            }
        }
        catch (Exception) { }
        return null;
    }

    private static string? ExtractExePathFromManifest(string jsonContent)
    {
        try
        {
            var installLocMatch = Regex.Match(jsonContent, "\"InstallLocation\"\\s*:\\s*\"([^\"]+)\"", RegexOptions.IgnoreCase);
            var launchExeMatch = Regex.Match(jsonContent, "\"LaunchExecutable\"\\s*:\\s*\"([^\"]+)\"", RegexOptions.IgnoreCase);

            if (installLocMatch.Success && launchExeMatch.Success)
            {
                string installDir = installLocMatch.Groups[1].Value.Replace("\\\\", "\\").Replace("/", "\\");
                string launchExe = launchExeMatch.Groups[1].Value.Replace("\\\\", "\\").Replace("/", "\\");

                string fullPath = Path.Combine(installDir, launchExe);
                return fullPath;
            }
        }
        catch (Exception) { }
        return null;
    }

    public static List<ScannedGame> GetAllInstalledGames()
    {
        return ScanService.ScanEpic();
    }
}

public static partial class ScanService
{
    public static List<ScannedGame> ScanEpic()
    {
        return new EpicPlatform().ScanAsync(CancellationToken.None).GetAwaiter().GetResult().Games ?? [];
    }

    public static bool CanValidateEpic => !string.IsNullOrEmpty(EpicGamesHelper.DetectEpicManifestDir());

    public static HashSet<string> GetEpicInstalledUrls()
    {
        return CanValidateEpic
            ? new HashSet<string>(ScanEpic().Select(x => x.ExePath), StringComparer.OrdinalIgnoreCase)
            : new HashSet<string>(StringComparer.OrdinalIgnoreCase);
    }
}

public static partial class PlatformScan
{
    internal static List<ScannedGame> ReadEpic(string directory) => EpicPlatform.ReadEpic(directory);
}
