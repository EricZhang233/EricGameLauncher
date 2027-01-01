using System.Net.Http.Json;
using System.Runtime.InteropServices;
using System.Xml;
using Windows.Management.Deployment;
[assembly: EricGameLauncher.RegisterPlatformAttribute<EricGameLauncher.XboxPlatform>(30)]

namespace EricGameLauncher;

internal sealed class XboxPlatform() : PlatformPlugin(XboxPlatform.RegisteredName, "xbox", LauncherConstants.XboxProtocol, LauncherConstants.XboxProtocol)
{
    internal const string RegisteredName = "Xbox";

    public override PlatformCapabilities Capabilities => base.Capabilities | PlatformCapabilities.Manager |
        PlatformCapabilities.Installation | PlatformCapabilities.Validation;
    public override PlatformAvailability Probe() => StoreHelper.Probe();
    public override bool IsManager(string path, string arguments) =>
        path.StartsWith(LauncherConstants.UwpAppsFolderPrefix + "Microsoft.GamingApp_", StringComparison.OrdinalIgnoreCase) ||
        string.Equals(Path.GetFileName(path), "XboxPcApp.exe", StringComparison.OrdinalIgnoreCase);

    public override bool? IsLocalTargetInstalled(string path) =>
        path.StartsWith(LauncherConstants.UwpAppsFolderPrefix, StringComparison.OrdinalIgnoreCase) ? StoreHelper.Installed(path) : null;

    public override async Task<PlatformRead> ScanAsync(CancellationToken token) =>
        await StoreHelper.GetAllInstalledGamesAsync(token);

    public override string? ConfirmedManager(string path) =>
        path.StartsWith(LauncherConstants.UwpAppsFolderPrefix, StringComparison.OrdinalIgnoreCase) ? LauncherConstants.XboxProtocol : null;

    public override async Task<GamePlatformInfo?> DetectAsync(string path, CancellationToken token)
    {
        if (ConfirmedManager(path) == null) return Detect(path);
        return await StoreHelper.IsGameAsync(path).WaitAsync(token)
            ? new() { PlatformName = Name, UrlProtocol = LauncherConstants.UwpAppsFolderPrefix, DefaultLauncherPath = LauncherConstants.XboxProtocol }
            : null;
    }

    public override bool MatchesExisting(ScannedGame game, string? command, string key) =>
        command?.Contains(game.ExePath.Replace(LauncherConstants.UwpAppsFolderPrefix, ""), StringComparison.OrdinalIgnoreCase) == true;

    public override Task<PlatformRead> ReadForDeletionAsync(CancellationToken token) => Task.FromResult(PlatformRead.FromLibrary([]));

    public override GameValidity Validate(string path, IReadOnlyList<ScannedGame> games, bool includeLocal) =>
        IsLocalTargetInstalled(path) switch { true => GameValidity.Valid, false => GameValidity.Invalid, null => GameValidity.Unknown };
}

public static class StoreHelper
{
    private static readonly PackageManager _packageManager = new PackageManager();
    private static readonly HttpClient _httpClient = new HttpClient { Timeout = TimeSpan.FromSeconds(10) };

    internal static PlatformAvailability Probe() => _packageManager.FindPackagesForUser("").Any()
        ? PlatformAvailability.Available : PlatformAvailability.Unknown;

    public static bool IsAppInstalled(string? path) => Installed(path) == true;

    internal static bool? Installed(string? path)
    {
        if (string.IsNullOrEmpty(path)) return false;
        if (!path.StartsWith(LauncherConstants.UwpAppsFolderPrefix, StringComparison.OrdinalIgnoreCase)) return false;

        try
        {
            string aumid = path.Substring(LauncherConstants.UwpAppsFolderPrefix.Length);
            string pfn = aumid.Contains("!") ? aumid.Split('!')[0] : aumid;
            var package = _packageManager.FindPackagesForUser("", pfn).FirstOrDefault();
            if (package != null) return true;
        }
        catch (Exception ex) { LogService.Write("Store", "Package query failed", ex); return null; }
        try
        {
            int hr = SHCreateItemFromParsingName(path, IntPtr.Zero, typeof(IShellItem).GUID, out var shellItem);
            if (hr == 0 && shellItem != null)
            {
                Marshal.ReleaseComObject(shellItem);
                return true;
            }
            return hr == unchecked((int)0x80070002) || hr == unchecked((int)0x80070003) ? false : null;
        }
        catch { return null; }
    }

    [DllImport("shell32.dll", CharSet = CharSet.Unicode, PreserveSig = true)]
    private static extern int SHCreateItemFromParsingName(
        [In, MarshalAs(UnmanagedType.LPWStr)] string pszPath,
        [In] IntPtr pbc,
        [In, MarshalAs(UnmanagedType.LPStruct)] Guid riid,
        [Out, MarshalAs(UnmanagedType.Interface)] out IShellItem ppv);

    [ComImport]
    [Guid("43826d1e-e718-42ee-bc55-a1e261c37bfe")]
    [InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IShellItem
    {
    }

    public static async Task<bool> IsGameAsync(string path)
    {
        if (string.IsNullOrEmpty(path)) return false;
        if (!path.StartsWith(LauncherConstants.UwpAppsFolderPrefix, StringComparison.OrdinalIgnoreCase)) return false;

        string aumid = path.Substring(LauncherConstants.UwpAppsFolderPrefix.Length);
        string pfn = aumid.Contains("!") ? aumid.Split('!')[0] : aumid;

        try
        {
            if (await CheckManifestForGameMarkersAsync(aumid)) return true;
            return await IsGameOnlineAsync(pfn);
        }
        catch { return false; }
    }

    private static async Task<bool> IsGameOnlineAsync(string pfn)
    {
        try
        {
            string url = $"https://displaycatalog.md.mp.microsoft.com/v7.0/products/lookup?market=US&languages=en-US&alternateId=PackageFamilyName&value={pfn}";
            var response = await _httpClient.GetFromJsonAsync<System.Text.Json.JsonElement>(url);

            if (response.TryGetProperty("Products", out var products) && products.GetArrayLength() > 0)
            {
                var product = products[0];
                if (product.TryGetProperty("ProductFamily", out var family))
                {
                    string familyStr = family.GetString() ?? "";
                    if (string.Equals(familyStr, "Games", StringComparison.OrdinalIgnoreCase))
                        return true;
                }

                if (product.TryGetProperty("ProductKind", out var kind))
                {
                    string kindStr = kind.GetString() ?? "";
                    if (string.Equals(kindStr, "Game", StringComparison.OrdinalIgnoreCase))
                        return true;
                }
            }
        }
        catch { }
        return false;
    }

    private static async Task<bool> CheckManifestForGameMarkersAsync(string aumid)
    {
        return await Task.Run(() =>
        {
            try
            {
                string pfn = aumid.Contains("!") ? aumid.Split('!')[0] : aumid;
                var package = _packageManager.FindPackagesForUser("", pfn).FirstOrDefault();
                if (package == null) return false;

                string manifestPath = Path.Combine(package.InstalledLocation.Path, "AppxManifest.xml");
                XmlDocument doc = new XmlDocument();
                doc.Load(manifestPath);

                XmlNamespaceManager nsmgr = new XmlNamespaceManager(doc.NameTable);
                nsmgr.AddNamespace("uap", "http://schemas.microsoft.com/appx/manifest/uap/windows10");
                nsmgr.AddNamespace("res", "http://schemas.microsoft.com/appx/manifest/foundation/windows10");

                var protocols = doc.SelectNodes("//*[local-name()='Protocol']", nsmgr);
                if (protocols != null)
                {
                    foreach (XmlNode protocol in protocols)
                    {
                        string? protoName = protocol.Attributes?["Name"]?.Value;
                        if (protoName != null && (protoName.Contains("xbox", StringComparison.OrdinalIgnoreCase) || protoName.StartsWith("ms-xbl-", StringComparison.OrdinalIgnoreCase)))
                            return true;
                    }
                }

                var capabilities = doc.SelectNodes("//*[local-name()='Capability' or local-name()='uap:Capability' or local-name()='resCap:Capability']", nsmgr);
                if (capabilities != null)
                {
                    foreach (XmlNode cap in capabilities)
                    {
                        string? capName = cap.Attributes?["Name"]?.Value;
                        if (capName != null && (capName.Contains("xbox", StringComparison.OrdinalIgnoreCase) || capName.Equals("gameList", StringComparison.OrdinalIgnoreCase)))
                            return true;
                    }
                }

                var extensions = doc.SelectNodes("//*[local-name()='Extension']", nsmgr);
                if (extensions != null)
                {
                    foreach (XmlNode ext in extensions)
                    {
                        string? category = ext.Attributes?["Category"]?.Value;
                        if (category != null && category.Contains("gameBar", StringComparison.OrdinalIgnoreCase))
                            return true;
                    }
                }
            }
            catch { }
            return false;
        });
    }

    public static async Task<List<ScannedGame>> GetAllInstalledGamesAsync(CancellationToken token = default)
    {
        var packages = _packageManager.FindPackagesForUser(string.Empty)
            .Where(package => !package.IsFramework && !package.IsResourcePackage).ToArray();
        var tasks = new List<Task<ScannedGame?>>();
        using var concurrency = new SemaphoreSlim(4);

        foreach (var package in packages)
        {
            tasks.Add(Task.Run(async () =>
            {
                await concurrency.WaitAsync(token);
                try
                {
                    var entries = await package.GetAppListEntriesAsync();
                    if (entries == null || entries.Count == 0) return null;

                    var entry = entries[0];
                    string aumid = entry.AppUserModelId;

                    if (await IsGameAsync(LauncherConstants.UwpAppsFolderPrefix + aumid))
                    {
                        return new ScannedGame
                        {
                            Title = entry.DisplayInfo.DisplayName ?? package.DisplayName,
                            ExePath = LauncherConstants.UwpAppsFolderPrefix + aumid,
                            PlatformBadge = XboxPlatform.RegisteredName
                        };
                    }
                }
                finally { concurrency.Release(); }
                return null;
            }));
        }

        var games = await Task.WhenAll(tasks);
        return games.OfType<ScannedGame>().ToList();
    }
}

public static partial class ScanService
{
    public static async Task<List<ScannedGame>> ScanXboxAsync()
    {
        return await StoreHelper.GetAllInstalledGamesAsync();
    }
}
