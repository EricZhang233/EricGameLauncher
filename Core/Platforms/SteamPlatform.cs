using System.Text;
using System.Text.RegularExpressions;

[assembly: EricGameLauncher.RegisterPlatformAttribute<EricGameLauncher.SteamPlatform>(10)]

namespace EricGameLauncher;

internal sealed class SteamPlatform() : ManifestPlatform(SteamPlatform.RegisteredName, "steam", LauncherConstants.SteamProtocol, "steam://open/main")
{
    internal const string RegisteredName = "Steam";

    public override bool IsManager(string path, string arguments) =>
        string.Equals(Path.GetFileName(path), "steam.exe", StringComparison.OrdinalIgnoreCase);

    public override PlatformCapabilities Capabilities => base.Capabilities | PlatformCapabilities.Manager | PlatformCapabilities.Executable;
    public override PlatformAvailability Probe() => SteamHelper.DetectSteamPath() == null ? PlatformAvailability.Missing : PlatformAvailability.Available;
    public override IEnumerable<string> DiscoverLibraries() =>
        SteamHelper.DetectSteamPath() is string root ? SteamLibraries(root) : [];

    public override List<ScannedGame> ReadLibrary(string directory, CancellationToken token) =>
        ReadSteam([directory], token);

    public override string? Identity(string path) =>
        path.StartsWith(LauncherConstants.SteamProtocol, StringComparison.OrdinalIgnoreCase) &&
        SteamHelper.ExtractAppIdFromUrl(path) is int id ? "Steam:" + id : null;

    public override bool HandlesExecutable(string path, bool shortcut) => shortcut
        ? path.Contains(LauncherConstants.SteamProtocol, StringComparison.OrdinalIgnoreCase)
        : SteamHelper.ExtractAppIdFromUrl(path) != null;

    public override string? ResolveExecutable(string path) => SteamHelper.GetExecutableFromSteamUrl(path);
    public override void ClearCache() => SteamHelper.ClearCache();

    internal static IEnumerable<string> SteamLibraries(string root)
    {
        var libraries = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { root };
        string file = Path.Combine(root, "steamapps", "libraryfolders.vdf");
        string content = File.ReadAllText(file);
        if (!content.Contains("libraryfolders", StringComparison.OrdinalIgnoreCase) || content.Count(x => x == '{') != content.Count(x => x == '}')) throw new InvalidDataException(file);
        var paths = Regex.Matches(content, "\"path\"\\s*\"([^\"]+)\"");
        int blocks = Regex.Matches(content, "\"[0-9]+\"\\s*\\{").Count;
        if (blocks != paths.Count) throw new InvalidDataException(file);
        foreach (Match match in paths) libraries.Add(match.Groups[1].Value.Replace("\\\\", "\\"));
        if (blocks == 0)
            foreach (Match match in Regex.Matches(content, "\"[0-9]+\"\\s*\"([^\"]+)\""))
            {
                string path = match.Groups[1].Value.Replace("\\\\", "\\");
                if (!Path.IsPathFullyQualified(path)) throw new InvalidDataException(file);
                libraries.Add(path);
            }
        return libraries;
    }

    internal static List<ScannedGame> ReadSteam(IEnumerable<string> libraries, CancellationToken token = default)
    {
        var games = new List<ScannedGame>();
        foreach (string library in libraries)
            foreach (string file in Directory.GetFiles(Path.Combine(library, "steamapps"), "appmanifest_*.acf"))
            {
                token.ThrowIfCancellationRequested();
                string content = File.ReadAllText(file);
                string Field(string key) => Regex.Match(content, "\"" + key + "\"\\s*\"([^\"]+)\"").Groups[1].Value;
                if (!int.TryParse(Field("appid"), out int id) || id <= 0 || Path.GetFileNameWithoutExtension(file) != "appmanifest_" + id || Field("name").Length == 0 || Field("installdir").Length == 0 ||
                    content.Count(x => x == '{') != content.Count(x => x == '}')) throw new InvalidDataException(file);
                if (id is 228980 or 1070560 or 1391110 or 1628350) continue;
                games.Add(new() { Title = Field("name"), ExePath = "steam://rungameid/" + id, PlatformBadge = SteamPlatform.RegisteredName });
            }
        return games;
    }
}

public class SteamGameInfo
{
    public int AppId { get; set; }
    public string? Name { get; set; }
    public string? InstallDir { get; set; }
    public string? Executable { get; set; }
    public string? FullExePath { get; set; }
}

public static class SteamHelper
{
    private static readonly string[] DefaultSteamPaths = ["Program Files (x86)\\Steam", "Program Files\\Steam", "Steam"];
    private static string? _cachedSteamPath;
    private static List<string>? _cachedLibraryFolders;
    private static DateTime _libraryStamp;

    public static int? ExtractAppIdFromUrl(string url)
    {
        if (string.IsNullOrEmpty(url)) return null;
        var match = Regex.Match(url, @"steam://(?:rungameid|run)/(\d+)", RegexOptions.IgnoreCase);
        return match.Success && int.TryParse(match.Groups[1].Value, out int appId) ? appId : null;
    }

    public static string? DetectSteamPath()
    {
        if (_cachedSteamPath != null && File.Exists(Path.Combine(_cachedSteamPath, "steam.exe"))) return _cachedSteamPath;
        try
        {
            using var key = Microsoft.Win32.Registry.CurrentUser.OpenSubKey(@"Software\Valve\Steam");
            if (key?.GetValue("SteamPath") is string regPath && !string.IsNullOrEmpty(regPath))
            {
                string normalizedPath = regPath.Replace("/", "\\");
                if (File.Exists(Path.Combine(normalizedPath, "steam.exe"))) return _cachedSteamPath = normalizedPath;
            }
        }
        catch (Exception) { }
        foreach (var drive in DriveInfo.GetDrives())
        {
            if (drive.DriveType != DriveType.Fixed) continue;
            foreach (var defaultPath in DefaultSteamPaths)
            {
                string fullPath = Path.Combine(drive.Name, defaultPath);
                if (File.Exists(Path.Combine(fullPath, "steam.exe"))) return _cachedSteamPath = fullPath;
            }
        }
        return null;
    }

    public static List<string> GetLibraryFolders()
    {
        var folders = new List<string>();
        string? steamPath = DetectSteamPath();
        if (string.IsNullOrEmpty(steamPath)) return folders;
        folders.Add(steamPath);
        string vdfPath = Path.Combine(steamPath, "steamapps", "libraryfolders.vdf");
        DateTime stamp = File.GetLastWriteTimeUtc(vdfPath);
        if (_cachedLibraryFolders != null && _libraryStamp == stamp) return _cachedLibraryFolders;
        _libraryStamp = stamp;
        if (!File.Exists(vdfPath)) return _cachedLibraryFolders = folders;
        try
        {
            string content = File.ReadAllText(vdfPath);
            var pathRegex = new Regex("\"path\"\\s*\"([^\"]+)\"");
            foreach (Match match in pathRegex.Matches(content))
            {
                string path = match.Groups[1].Value.Replace("\\\\", "\\");
                if (Directory.Exists(path) && !folders.Contains(path, StringComparer.OrdinalIgnoreCase)) folders.Add(path);
            }
        }
        catch (Exception) { }
        return _cachedLibraryFolders = folders.Where(Directory.Exists).ToList();
    }

    public static SteamGameInfo? GetGameInfo(int appId)
    {
        var libraryFolders = GetLibraryFolders();
        string? installDir = null, gameName = null, libraryPath = null;
        foreach (var libFolder in libraryFolders)
        {
            string manifestPath = Path.Combine(libFolder, "steamapps", $"appmanifest_{appId}.acf");
            if (File.Exists(manifestPath))
            {
                try
                {
                    string content = File.ReadAllText(manifestPath);
                    var installDirMatch = Regex.Match(content, "\"installdir\"\\s*\"([^\"]+)\"");
                    if (installDirMatch.Success) { installDir = installDirMatch.Groups[1].Value; libraryPath = libFolder; }
                    var nameMatch = Regex.Match(content, "\"name\"\\s*\"([^\"]+)\"");
                    if (nameMatch.Success) gameName = nameMatch.Groups[1].Value;
                    if (!string.IsNullOrEmpty(installDir)) break;
                }
                catch (Exception) { }
            }
        }
        if (string.IsNullOrEmpty(installDir) || string.IsNullOrEmpty(libraryPath)) return null;
        string gameDir = Path.Combine(libraryPath, "steamapps", "common", installDir);

        string? fullExePath = FindMainExecutable(gameDir, gameName);

        if (string.IsNullOrEmpty(fullExePath) || !File.Exists(fullExePath))
        {
            string? steamPath = DetectSteamPath();
            if (!string.IsNullOrEmpty(steamPath))
            {
                string backupIcon = Path.Combine(steamPath, "appcache", "librarycache", $"{appId}_icon.jpg");
                if (File.Exists(backupIcon)) fullExePath = backupIcon;
            }
        }

        return new SteamGameInfo { AppId = appId, Name = gameName, InstallDir = installDir, Executable = Path.GetFileName(fullExePath), FullExePath = fullExePath };
    }

    public static string? GetExecutableFromSteamUrl(string steamUrl)
    {
        var appId = ExtractAppIdFromUrl(steamUrl);
        return appId == null ? null : GetGameInfo(appId.Value)?.FullExePath;
    }

    private static string ReadCString(BinaryReader reader)
    {
        const int MaxLen = 4096;
        var bytes = new List<byte>(64);
        byte b;
        while (bytes.Count < MaxLen && (b = reader.ReadByte()) != 0) bytes.Add(b);
        return Encoding.UTF8.GetString(bytes.ToArray());
    }

    private static string? FindMainExecutable(string gameDir, string? gameName)
    {
        try
        {
            if (!Directory.Exists(gameDir)) return null;

            var exeFiles = new List<string>();
            foreach (var file in Directory.EnumerateFiles(gameDir, "*.exe", SearchOption.TopDirectoryOnly)) exeFiles.Add(file);
            foreach (var subDir in Directory.EnumerateDirectories(gameDir))
            {
                try
                {
                    string dirName = Path.GetFileName(subDir).ToLower();
                    if (dirName == "engine" || dirName == "redist") continue;
                    foreach (var file in Directory.EnumerateFiles(subDir, "*.exe", SearchOption.TopDirectoryOnly)) exeFiles.Add(file);
                }
                catch { }
            }

            if (exeFiles.Count == 0) return null;

            var excludePatterns = new[] { "unins", "uninst", "setup", "install", "crash", "report", "update", "launcher", "redist", "vcredist", "dxsetup", "ue4prereq", "dotnet", "directx", "easyanticheat", "eac_launcher" };

            string normalizedGameName = string.IsNullOrEmpty(gameName) ? "" : Regex.Replace(gameName.ToLower(), @"[^a-z0-9]", "");
            string normalizedDirName = Regex.Replace(Path.GetFileName(gameDir).ToLower(), @"[^a-z0-9]", "");

            var scoredCandidates = exeFiles.Select(f =>
            {
                int score = 0;
                string fileName = Path.GetFileNameWithoutExtension(f).ToLower();
                string normalizedFileName = Regex.Replace(fileName, @"[^a-z0-9]", "");

                if (excludePatterns.Any(p => fileName.Contains(p))) score -= 1000;

                if (normalizedFileName == normalizedGameName || normalizedFileName == normalizedDirName) score += 50;
                else if (normalizedFileName.Contains(normalizedGameName) || normalizedGameName.Contains(normalizedFileName)) score += 30;

                long length = new FileInfo(f).Length;
                if (length > 10 * 1024 * 1024) score += 30;
                else if (length > 1 * 1024 * 1024) score += 15;

                string? dir = Path.GetDirectoryName(f);
                if (dir != null && dir.Equals(gameDir, StringComparison.OrdinalIgnoreCase)) score += 20;

                return new { Path = f, Score = score, Length = length };
            });

            return scoredCandidates
                .OrderByDescending(c => c.Score)
                .ThenByDescending(c => c.Length)
                .FirstOrDefault()?.Path;
        }
        catch (Exception) { return null; }
    }

    public static void ClearCache() { _cachedSteamPath = null; _cachedLibraryFolders = null; }

    public static List<ScannedGame> GetAllInstalledGames()
    {
        return ScanService.ScanSteam();
    }
}

public static partial class ScanService
{
    public static List<ScannedGame> ScanSteam()
    {
        return new SteamPlatform().ScanAsync(CancellationToken.None).GetAwaiter().GetResult().Games ?? [];
    }

    public static bool CanValidateSteam => !string.IsNullOrEmpty(SteamHelper.DetectSteamPath());

    public static HashSet<string> GetSteamInstalledUrls()
    {
        return CanValidateSteam
            ? new HashSet<string>(ScanSteam().Select(x => x.ExePath), StringComparer.OrdinalIgnoreCase)
            : new HashSet<string>(StringComparer.OrdinalIgnoreCase);
    }
}

public static partial class PlatformScan
{
    internal static IEnumerable<string> SteamLibraries(string root) => SteamPlatform.SteamLibraries(root);
    internal static List<ScannedGame> ReadSteam(IEnumerable<string> libraries) => SteamPlatform.ReadSteam(libraries);
}
