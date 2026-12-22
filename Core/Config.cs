using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using YamlDotNet.Serialization;
using YamlDotNet.Serialization.NamingConventions;

namespace EricGameLauncher;

public class AppSettings
{
    public const double MinimumIconSize = 32;
    public const double MaximumIconSize = 512;
    [YamlMember(Alias = "launchMode")]
    public string LaunchMode { get; set; } = "single";

    [YamlMember(Alias = "closeAfterLaunch")]
    public bool CloseAfterLaunch { get; set; } = false;

    [YamlMember(Alias = "quickStart")]
    public bool QuickStart { get; set; } = false;

    [YamlMember(Alias = "iconSize")]
    public double IconSize
    {
        get => _iconSize;
        set
        {
            if (double.IsFinite(value) && value >= MinimumIconSize && value <= MaximumIconSize) _iconSize = value;
            else
            {
                _iconSize = 118;
                LogService.Write("Config", "Invalid stored icon size replaced with default");
            }
        }
    }
    private double _iconSize = 118;

    [YamlMember(Alias = "updateChannel")]
    public string UpdateChannel { get; set; } = "stable";

    [YamlMember(Alias = "window")]
    public WindowBoundsInfo Window { get; set; } = new();

    [YamlMember(Alias = "githubToken")]
    public string GitHubToken { get; set; } = "";

    [YamlMember(Alias = "appIconPath")]
    public string AppIconPath { get; set; } = "";

    [YamlMember(Alias = "appTitle")]
    public string AppTitle { get; set; } = "";

    [YamlMember(Alias = "language")]
    public string Language { get; set; } = "system";
}

public class WindowBoundsInfo
{
    [YamlMember(Alias = "x")]
    public int X { get; set; } = -1;
    [YamlMember(Alias = "y")]
    public int Y { get; set; } = -1;
    [YamlMember(Alias = "width")]
    public int Width { get; set; } = 950;
    [YamlMember(Alias = "height")]
    public int Height { get; set; } = 650;
}

public class ItemsData
{
    [YamlMember(Alias = "version")]
    public int Version { get; set; } = ConfigService.CurrentConfigVersion;

    [YamlMember(Alias = "items")]
    public List<AppItemDto> Items { get; set; } = [];

    [YamlMember(Alias = "recycleBin")]
    public List<AppItemDto> RecycleBinItems { get; set; } = [];
}

public class ServerConfigInfo
{
    [YamlMember(Alias = "forceUpdate")]
    public ForceUpdateInfo? ForceUpdate { get; set; }

    [YamlMember(Alias = "announcements")]
    public List<Announcement>? Announcements { get; set; }
}

public class ForceUpdateInfo
{
    [YamlMember(Alias = "minVersion")]
    public string MinVersion { get; set; } = "";
}

public static class ServerConfigManager
{
    private static readonly HttpClient client = new HttpClient();
    public static ServerConfigInfo? CurrentConfig { get; private set; }
    public static event Action? AnnouncementsUpdated;
    private const string ReadIdsFileName = updater.cfgver.StoragePaths.AnnouncementsFileName;
    private static HashSet<string> _readIds = new(StringComparer.OrdinalIgnoreCase);
    public static string ReadIdsPath => Path.Combine(ConfigService.SystemCachePath, ReadIdsFileName);

    public static bool LoadReadIds()
    {
        try
        {
            lock (ConfigPersistence.Gate)
            {
            string cacheDir = ConfigService.SystemCachePath;
            using var lease = ConfigPersistence.Enter(cacheDir);
            if (!Directory.Exists(cacheDir)) Directory.CreateDirectory(cacheDir);
            string path = Path.Combine(cacheDir, ReadIdsFileName);
            if (File.Exists(path))
            {
                var lines = File.ReadAllLines(path);
                _readIds = new HashSet<string>(lines.Where(l => !string.IsNullOrWhiteSpace(l)).Select(l => l.Trim()), StringComparer.OrdinalIgnoreCase);
            }
            else
            {
                _readIds = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            }
            }
            return true;
        }
        catch (Exception ex) { LogService.Write("Announcement", "Read markers reload failed", ex); return false; }
    }

    public static void SaveReadIds()
    {
        lock (ConfigPersistence.Gate)
        {
            string cacheDir = ConfigService.SystemCachePath;
            Directory.CreateDirectory(cacheDir);
            using var lease = ConfigPersistence.Enter(cacheDir);
            var latest = File.Exists(ReadIdsPath) ? File.ReadAllLines(ReadIdsPath).Where(x => !string.IsNullOrWhiteSpace(x)).Select(x => x.Trim()).ToHashSet(StringComparer.OrdinalIgnoreCase) : new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            latest.UnionWith(_readIds);
            AtomicFile.Write(ReadIdsPath, string.Join(Environment.NewLine, latest.Order(StringComparer.OrdinalIgnoreCase)));
            _readIds = latest;
        }
    }

    public static bool IsRead(string id) { lock (ConfigPersistence.Gate) return !string.IsNullOrEmpty(id) && _readIds.Contains(id); }

    public static void MarkAsRead(string id, bool notify = true)
    {
        if (string.IsNullOrEmpty(id)) return;
        lock (ConfigPersistence.Gate)
        {
            var before = _readIds.ToHashSet(StringComparer.OrdinalIgnoreCase);
            _readIds.Add(id);
            try { SaveReadIds(); }
            catch { _readIds = before; throw; }
            if (notify)
            {
                try { AnnouncementsUpdated?.Invoke(); } catch { }
            }
        }
    }

    public static Task FetchConfigAsync(CancellationToken cancellationToken = default)
        => FetchConfigAsync(client, "https://raw.githubusercontent.com/EricZhang233/EricGameLauncher/master/ServerCfg.yaml", cancellationToken);

    internal static async Task FetchConfigAsync(HttpClient source, string url, CancellationToken cancellationToken = default)
    {
        using (LogService.StartOperation("Config", "FetchConfigAsync"))
        {
            var sw = System.Diagnostics.Stopwatch.StartNew();
            try
            {
                LogService.Write("Network", "ServerConfig Fetch Start");
                using var request = new HttpRequestMessage(HttpMethod.Get, url);
                request.Headers.UserAgent.ParseAdd("EricGameLauncher");
                using var response = await source.SendAsync(request, cancellationToken);
                response.EnsureSuccessStatusCode();
                var content = await response.Content.ReadAsStringAsync(cancellationToken);

                var deserializer = new DeserializerBuilder()
                    .IgnoreUnmatchedProperties()
                    .Build();

                var parsed = deserializer.Deserialize<ServerConfigInfo>(content) ?? throw new InvalidDataException(Text.T("ServerConfig_Invalid"));
                if (parsed.Announcements != null)
                {
                    foreach (var a in parsed.Announcements)
                    {
                        a.Position = (a.Position ?? "").Trim().ToLowerInvariant();
                        a.TitleCn = NormalizeSingleLine(a.TitleCn);
                        a.TitleZh = NormalizeSingleLine(a.TitleZh);
                        a.TitleEn = NormalizeSingleLine(a.TitleEn);
                        a.BodyCn = NormalizeMultiline(a.BodyCn).Trim();
                        a.BodyZh = NormalizeMultiline(a.BodyZh).Trim();
                        a.BodyEn = NormalizeMultiline(a.BodyEn).Trim();
                    }

                    var first = parsed.Announcements.FirstOrDefault();
                    if (first != null)
                    {
                        LogService.Write("Announcement", $"Parsed announcements count={parsed.Announcements.Count} firstId={first.Id} titleCnLen={first.TitleCn.Length} titleZhLen={first.TitleZh.Length} titleEnLen={first.TitleEn.Length} bodyCnLen={first.BodyCn.Length} bodyZhLen={first.BodyZh.Length} bodyEnLen={first.BodyEn.Length}");
                    }
                }
                cancellationToken.ThrowIfCancellationRequested();
                CurrentConfig = parsed;
                try { AnnouncementsUpdated?.Invoke(); } catch (Exception ex) { LogService.Write("Announcement", "Notification failed", ex); }
                LogService.Write("Network", $"ServerConfig Fetch End (YAML) Duration={sw.ElapsedMilliseconds}ms Size={content?.Length ?? 0}");
            }
            catch (Exception ex)
            {
                LogService.Write("Network", $"ServerConfig Fetch Failed Duration={sw.ElapsedMilliseconds}ms", ex);
                throw;
            }
        }
    }

    private static string NormalizeSingleLine(string? s)
    {
        if (string.IsNullOrEmpty(s)) return "";
        var normalized = s.Replace("\r\n", "\n").Replace("\r", "\n");
        normalized = System.Text.RegularExpressions.Regex.Replace(normalized, "\n+", " ");
        return normalized.Trim();
    }

    private static string NormalizeMultiline(string? s)
    {
        if (string.IsNullOrEmpty(s)) return "";
        var normalized = s.Replace("\r\n", "\n").Replace("\r", "\n");
        var lines = normalized.Split('\n');
        for (int i = 0; i < lines.Length; i++)
            lines[i] = lines[i].TrimEnd();
        return string.Join("\n", lines);
    }

    public static List<Announcement> GetActiveAnnouncements()
    {
        var now = DateTime.UtcNow;
        var anns = CurrentConfig?.Announcements ?? new List<Announcement>();
        return anns
            .Where(a => a.Visible && (a.GetTimeValue() == null || a.GetTimeValue()!.Value.UtcDateTime <= now))
            .OrderBy(a => a.GetPositionPriority())
            .ThenByDescending(a => a.GetTimeValue() ?? DateTimeOffset.MinValue)
            .ToList();
    }
}

public static partial class ConfigService
{
    private const string SettingsFileName = "settings.yaml";
    private const string ItemsFileName = "items.yaml";
    private const string IconFolderName = "ico";

    public const int CurrentConfigVersion = 1;

    public static bool RequiresMigration { get; private set; } = false;
    private static bool _blockSaving = false;
    private static readonly byte[] TokenEntropy = Encoding.UTF8.GetBytes("EricGameLauncher.GitHubToken.v1");

    internal static string SystemBasePath => updater.cfgver.StoragePaths.LatestGlobal;
    private static string PortableBasePath => updater.cfgver.StoragePaths.PortableHistory(AppPaths.InstallDirectory)[^1];

    private static string? _overrideSystemCachePath;
    public static string SystemCachePath => _overrideSystemCachePath ?? updater.cfgver.StoragePaths.LatestCache;
    internal static string LogFailurePath => Path.Combine(updater.cfgver.StoragePaths.LatestCache, "log-error.txt");

    private static bool _debugModeApplied = false;
    private static bool _initialized = false;
    private static bool _storageModeLocked;

    public static bool IsStorageModeLocked => _storageModeLocked || (!_debugModeApplied && AppInstallService.IsInstalled);

    public static string SettingsFilePath => Path.Combine(CurrentDataPath, SettingsFileName);
    public static string ItemsFilePath => Path.Combine(CurrentDataPath, ItemsFileName);
    public static string FixedCachePath => Path.Combine(CurrentDataPath, IconFolderName);
    public static string CurrentDataPath { get; private set; } = "";
    private static AppSettings? _settings;
    private static ItemsData? _itemsData;
    private static string _memoryToken = "";
    private static string _tokenBaseline = "";
    private static AppSettings? _settingsBaseline;
    private static bool _settingsInvalid;
    private static bool _itemsInvalid;
    public static string? LoadError { get; private set; }

    public static string LaunchMode
    {
        get => _settings?.LaunchMode ?? "single";
        set { if (_settings != null) _settings.LaunchMode = value; }
    }

    public static event Action? DataChanged;

    public static void Initialize()
    {
        var sw = System.Diagnostics.Stopwatch.StartNew();
        LogService.Write("Config", "Initialize Start");
        if (_initialized)
        {
            LogService.Write("Config", "Initialize skipped, config already loaded");
            return;
        }
        _initialized = true;
        if (_debugModeApplied)
        {
            try { LogService.Write("Config", "Initialize detected debug mode, skipping normal path selection"); } catch { }
            if (!Directory.Exists(CurrentDataPath)) Directory.CreateDirectory(CurrentDataPath);
            if (!Directory.Exists(FixedCachePath)) Directory.CreateDirectory(FixedCachePath);
            if (!Directory.Exists(SystemCachePath)) Directory.CreateDirectory(SystemCachePath);
            LoadConfigData();
            Text.Load(Language);
            IconCacheMaintenance.Sweep();
            LogService.Write("Config", $"Initialize End path={CurrentDataPath} mode=Debug duration={sw.ElapsedMilliseconds}ms");
            return;
        }

        CurrentDataPath = StartupDataPath(out _storageModeLocked);
        if (_storageModeLocked) LogService.Write("Config", $"Storage mode locked to System installDir={AppPaths.InstallDirectory}");

        if (!Directory.Exists(CurrentDataPath)) Directory.CreateDirectory(CurrentDataPath);
        if (!Directory.Exists(FixedCachePath)) Directory.CreateDirectory(FixedCachePath);

        LoadConfigData();
        QuickStartService.LoadInstalledPreference();
        Text.Load(Language);
        IconCacheMaintenance.Sweep();
        NormalizeSettingsFile();
        LogService.Write("Config", $"Initialize End path={CurrentDataPath} mode={(CurrentDataPath == SystemBasePath ? "System" : "Portable")} duration={sw.ElapsedMilliseconds}ms");
    }

    private static string StartupDataPath(out bool locked)
    {
        locked = StoragePolicy.RequiresSystemMode(AppPaths.InstallDirectory);
        if (locked) return SystemBasePath;
        string mode = File.Exists(StorageMigration.ModeFile) ? File.ReadAllText(StorageMigration.ModeFile).Trim() : "";
        if (mode == "system") return SystemBasePath;
        var portable = updater.cfgver.StoragePaths.PortableHistory(AppPaths.InstallDirectory);
        return mode == "portable" || portable.Any(updater.cfgver.StorageDocuments.HasSplitFiles)
            ? portable[^1] : SystemBasePath;
    }

    internal static string? PortableMigrationRoot => _debugModeApplied || StartupDataPath(out _) == SystemBasePath
        ? null : AppPaths.InstallDirectory;

    internal static bool IsDebugStorage => _debugModeApplied;

    public static void Reload()
    {
        if (string.IsNullOrEmpty(CurrentDataPath))
        {
            LogService.Write("Config", "Reload skipped, data path unavailable");
            return;
        }

        var sw = System.Diagnostics.Stopwatch.StartNew();
        LoadConfigData();
        QuickStartService.LoadInstalledPreference();
        Text.Load(Language);
        LogService.Write("Config", $"Reload End path={CurrentDataPath} duration={sw.ElapsedMilliseconds}ms");
    }

    public static void ApplyDebugMode(string baseDir)
    {
        try
        {
            if (string.IsNullOrEmpty(baseDir)) return;
            string dataPath = Path.Combine(baseDir, "Data");
            string cachePath = Path.Combine(baseDir, "Cache");
            CurrentDataPath = dataPath;
            _overrideSystemCachePath = cachePath;
            _debugModeApplied = true;
            if (!Directory.Exists(CurrentDataPath)) Directory.CreateDirectory(CurrentDataPath);
            if (!Directory.Exists(FixedCachePath)) Directory.CreateDirectory(FixedCachePath);
            if (!Directory.Exists(SystemCachePath)) Directory.CreateDirectory(SystemCachePath);
            LogService.Write("Config", $"ApplyDebugMode applied baseDir={baseDir} data={CurrentDataPath} cache={SystemCachePath}");
        }
        catch (Exception ex) { LogService.Write("Config", "ApplyDebugMode failed", ex); }
    }

    public static void SwitchStorageMode(bool useSystemPath)
    {
        lock (ConfigPersistence.Gate)
        {
            if (IsStorageModeLocked && !useSystemPath)
            {
                LogService.Write("Config", "Portable storage switch rejected for protected installation");
                throw new InvalidOperationException(Text.Cli("ErrStorageLocked"));
            }
            string newPath = useSystemPath ? SystemBasePath : PortableBasePath;
            if (CurrentDataPath == newPath) return;
            SaveAll();
            StorageMigration.Transfer(CurrentDataPath, newPath, useSystemPath);
            CurrentDataPath = newPath;
            SteamHelper.ClearCache();
            LoadConfigData();
        }
        DataChanged?.Invoke();
    }

    public static Task SwitchStorageModeAsync(bool useSystemPath) => Task.Run(() => SwitchStorageMode(useSystemPath));

    public static void SaveItems(List<AppItem> items, List<AppItem> recycleItems, bool triggerEvent = true)
    {
        MutateItems((current, recycled) =>
        {
            var expected = _itemsData ?? new ItemsData();
            MergeItems(current, items, expected.Items, x => x.Id, x => x.Id);
            MergeItems(recycled, recycleItems, expected.RecycleBinItems, x => x.RecycleId ?? "", x => x.RecycleId ?? "");
        }, triggerEvent);
    }

    private static void MergeItems(List<AppItem> current, List<AppItem> proposed, List<AppItemDto> baseline, Func<AppItem, string> keyOf, Func<AppItemDto, string> baselineKeyOf)
    {
        var before = baseline.ToDictionary(baselineKeyOf, StringComparer.OrdinalIgnoreCase);
        var after = proposed.ToDictionary(keyOf, StringComparer.OrdinalIgnoreCase);
        current.RemoveAll(x => before.ContainsKey(keyOf(x)) && !after.ContainsKey(keyOf(x)));
        foreach (var item in proposed)
        {
            string key = keyOf(item);
            if (before.TryGetValue(key, out var old))
            {
                var proposal = AppItemDto.FromViewModel(item);
                proposal.LaunchCount = old.LaunchCount;
                if (ConfigPersistence.Equal(old, proposal)) continue;
            }
            int index = current.FindIndex(x => keyOf(x).Equals(key, StringComparison.OrdinalIgnoreCase));
            if (index >= 0)
            {
                item.LaunchCount = current[index].LaunchCount;
                current[index] = item;
            }
            else if (!before.ContainsKey(key)) current.Add(item);
        }
    }

    internal static long? IncrementLaunchCount(string id)
    {
        lock (ConfigPersistence.Gate)
        {
            FollowStorageMode();
            using var lease = ConfigPersistence.Enter(CurrentDataPath);
            if (_blockSaving) throw new DataFileException(ItemsFilePath);
            var data = ReadItems();
            var item = data.Items.Find(x => x.Id.Equals(id, StringComparison.OrdinalIgnoreCase));
            if (item == null) return null;
            long previous = Math.Max(0, item.LaunchCount);
            if (previous == long.MaxValue) return previous;
            item.LaunchCount = previous + 1;
            AtomicFile.Write(ItemsFilePath, ConfigPersistence.Serializer.Serialize(data));
            _itemsData = data;
            _itemsInvalid = false;
            LogService.Write("Launch", $"Launch count saved id={id} count={item.LaunchCount}");
            return item.LaunchCount;
        }
    }

    public static void MutateItems(Action<List<AppItem>, List<AppItem>> change, bool triggerEvent = true)
    {
        lock (ConfigPersistence.Gate)
        {
            FollowStorageMode();
            using var lease = ConfigPersistence.Enter(CurrentDataPath);
            if (_blockSaving) throw new DataFileException(ItemsFilePath);
            var data = ReadItems();
            var items = data.Items.Select(x => x.ToViewModel(FixedCachePath)).ToList();
            var recycled = data.RecycleBinItems.Select(x => x.ToViewModel(FixedCachePath)).ToList();
            change(items, recycled);
            var activeIds = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var item in items)
            {
                if (string.IsNullOrWhiteSpace(item.Id) || !activeIds.Add(item.Id)) throw new DataFileException(ItemsFilePath);
                item.Status = 0;
                item.DeletedAt = null;
                item.RecycleId = null;
            }
            var recycleKeys = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var item in recycled)
                if (string.IsNullOrWhiteSpace(item.RecycleId) || !recycleKeys.Add(item.RecycleId)) throw new DataFileException(ItemsFilePath);
            var updated = new ItemsData { Items = items.Select(AppItemDto.FromViewModel).ToList(), RecycleBinItems = recycled.Select(AppItemDto.FromViewModel).ToList() };
            if (!ConfigPersistence.Equal(data, updated)) AtomicFile.Write(ItemsFilePath, ConfigPersistence.Serializer.Serialize(updated));
            _itemsData = updated;
            _itemsInvalid = false;
            IconCacheMaintenance.Referenced(items.Concat(recycled).Select(x => x.IconPath));
        }
        if (triggerEvent) DataChanged?.Invoke();
    }

    private static ItemsData ReadItems()
    {
        var data = ConfigPersistence.Read<ItemsData>(ItemsFilePath);
        if (data.Version != CurrentConfigVersion) throw new DataFileException(ItemsFilePath);
        data.Items ??= [];
        data.RecycleBinItems ??= [];
        var activeIds = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var item in data.Items)
            if (string.IsNullOrWhiteSpace(item.Id) || !activeIds.Add(item.Id)) throw new DataFileException(ItemsFilePath);
        var recycleKeys = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var item in data.RecycleBinItems)
            if (string.IsNullOrWhiteSpace(item.RecycleId) || !recycleKeys.Add(item.RecycleId)) throw new DataFileException(ItemsFilePath);
        return data;
    }

    private static void RefreshItemsCache()
    {
        lock (ConfigPersistence.Gate)
        {
            FollowStorageMode();
            if (_blockSaving) return;
            try
            {
                using var lease = ConfigPersistence.Enter(CurrentDataPath);
                _itemsData = ReadItems();
                _itemsInvalid = false;
                if (!_settingsInvalid) LoadError = null;
            }
            catch (Exception ex) { _itemsInvalid = true; LoadError = ex.Message; LogService.Write("Config", "Items reload failed; original file preserved", ex); }
        }
    }

    public static List<AppItem> LoadItems()
    {
        RefreshItemsCache();
        var dtos = _itemsData?.Items ?? [];
        LogService.Write("Config", $"LoadItems count={dtos.Count}");
        var items = dtos.Select(dto => dto.ToViewModel(FixedCachePath)).ToList();
        for (int i = 0; i < items.Count; i++)
        {
            items[i].SortOrder = i;
        }
        return items;
    }

    public static List<AppItem> LoadRecycleBinItems()
    {
        RefreshItemsCache();
        var dtos = _itemsData?.RecycleBinItems ?? [];
        LogService.Write("Config", $"LoadRecycleBinItems count={dtos.Count}");
        var items = dtos.Select(dto => dto.ToViewModel(FixedCachePath)).ToList();
        for (int i = 0; i < items.Count; i++)
        {
            items[i].SortOrder = i;
        }
        return items;
    }

    private static void LoadConfigData()
    {
        lock (ConfigPersistence.Gate)
        {
        using var lease = ConfigPersistence.Enter(CurrentDataPath);
        Text.Load(Language);
        LoadError = null;
        _settingsInvalid = false;
        _itemsInvalid = false;
        RequiresMigration = false;
        _blockSaving = false;
        try
        {
            LogService.Write("Config", "LoadConfigData Start");
            if (string.IsNullOrEmpty(CurrentDataPath)) { _settings = new AppSettings(); _itemsData = new ItemsData(); return; }

            string settingsPath = Path.Combine(CurrentDataPath, SettingsFileName);
            string itemsPath = Path.Combine(CurrentDataPath, ItemsFileName);

            if (File.Exists(settingsPath))
            {
                try
                {
                    string settingsYaml = File.ReadAllText(settingsPath);
                    if (string.IsNullOrWhiteSpace(settingsYaml)) throw new InvalidDataException();
                    var deserializer = new DeserializerBuilder()
                        .WithNamingConvention(CamelCaseNamingConvention.Instance)
                        .IgnoreUnmatchedProperties()
                        .Build();
                    _settings = deserializer.Deserialize<AppSettings>(settingsYaml) ?? throw new InvalidDataException();
                    _settingsBaseline = ConfigPersistence.Clone(_settings);
                    _memoryToken = "";
                    string loadedToken = _settings.GitHubToken ?? "";
                    if (!string.IsNullOrEmpty(loadedToken))
                    {
                        string decrypted = DecryptToken(loadedToken);
                        if (!string.IsNullOrEmpty(decrypted))
                        {
                            _memoryToken = decrypted;
                        }
                        else if (loadedToken.StartsWith("ghp_", StringComparison.Ordinal) || loadedToken.StartsWith("github_pat_", StringComparison.Ordinal))
                        {
                            _memoryToken = loadedToken;
                            LogService.Write("Config", "LoadConfigData migrated legacy plaintext token");
                        }
                        else LogService.Write("Config", "Token cannot be decrypted; encrypted value preserved");
                    }
                    _tokenBaseline = _memoryToken;
                }
                catch (Exception ex) { LogService.Write("Config", "LoadConfigData settings load failed", ex); _settings ??= new AppSettings(); _settingsInvalid = true; LoadError = string.Format(Text.T("DataFile_Error"), settingsPath); }
            }
            else
            {
                _settings = new AppSettings();
                _settingsBaseline = ConfigPersistence.Clone(_settings);
                _memoryToken = _tokenBaseline = "";
            }

            if (File.Exists(itemsPath))
            {
                try
                {
                    string itemsYaml = File.ReadAllText(itemsPath);
                    var deserializer = ConfigPersistence.Deserializer;
                    if (string.IsNullOrWhiteSpace(itemsYaml)) throw new InvalidDataException();
                    _itemsData = deserializer.Deserialize<ItemsData>(itemsYaml) ?? throw new InvalidDataException();
                }
                catch (Exception ex) { LogService.Write("Config", "LoadConfigData items load failed", ex); _itemsData ??= new ItemsData(); _itemsInvalid = true; LoadError = string.Format(Text.T("DataFile_Error"), itemsPath); }
            }
            else
            {
                _itemsData = new ItemsData();
            }

            if (_itemsData.Version != CurrentConfigVersion)
            {
                RequiresMigration = true;
                _blockSaving = true;
                _itemsData = new ItemsData();
                LogService.Write("Config", "LoadConfigData version mismatch, migration required");
                return;
            }

            _settings ??= new AppSettings();
            _itemsData ??= new ItemsData();
            if (_itemsInvalid) return;
            _itemsData.Items ??= [];
            _itemsData.RecycleBinItems ??= [];

            if (_itemsData.RecycleBinItems.Count == 0 && _itemsData.Items.Any(x => x.Status != (int)AppItemStatus.Normal))
            {
                var normalItems = _itemsData.Items.Where(x => x.Status == (int)AppItemStatus.Normal).ToList();
                var recycleItems = _itemsData.Items.Where(x => x.Status != (int)AppItemStatus.Normal).ToList();
                _itemsData.Items = normalItems;
                _itemsData.RecycleBinItems = recycleItems;
            }
            bool normalized = false;
            foreach (var dto in _itemsData.Items.Concat(_itemsData.RecycleBinItems))
            {
                if (!string.IsNullOrEmpty(dto.Id)) continue;
                dto.Id = string.IsNullOrWhiteSpace(dto.Actions?.Main?.Path) ? Guid.NewGuid().ToString("N")[..16] : PathHashHelper.GetPathHash(dto.Actions.Main.Path);
                normalized = true;
            }
            if (_itemsData.Items.Any(x => x.Status != (int)AppItemStatus.Normal))
            {
                var moveItems = _itemsData.Items.Where(x => x.Status != (int)AppItemStatus.Normal).ToList();
                _itemsData.Items = _itemsData.Items.Where(x => x.Status == (int)AppItemStatus.Normal).ToList();
                var movedKeys = new HashSet<string>(_itemsData.RecycleBinItems.Select(x => x.RecycleId ?? "").Where(x => x.Length > 0), StringComparer.OrdinalIgnoreCase);
                foreach (var item in moveItems)
                {
                    string recycleId;
                    do { recycleId = PathHashHelper.NewRandomId(); } while (!movedKeys.Add(recycleId));
                    item.RecycleId = recycleId;
                    _itemsData.RecycleBinItems.Add(item);
                }
                normalized = true;
            }
            var recycleKeys = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var item in _itemsData.RecycleBinItems)
            {
                if (item.Status == (int)AppItemStatus.Normal)
                {
                    item.Status = (int)AppItemStatus.Recycled;
                    item.DeletedAt = null;
                    normalized = true;
                }
                if (!string.IsNullOrEmpty(item.RecycleId) && recycleKeys.Add(item.RecycleId)) continue;
                string recycleId;
                do { recycleId = PathHashHelper.NewRandomId(); } while (!recycleKeys.Add(recycleId));
                item.RecycleId = recycleId;
                normalized = true;
            }
            var activeIds = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var dto in _itemsData.Items)
            {
                if (!dto.IsPlatform.HasValue || !dto.Pin.HasValue)
                {
                    dto.IsPlatform ??= PlatformRecognition.IsPlatform(dto.Actions?.Main?.Path);
                    dto.Pin ??= dto.IsPlatform.Value;
                    normalized = true;
                }
                if (string.IsNullOrWhiteSpace(dto.Id) || !activeIds.Add(dto.Id)) { _itemsInvalid = true; throw new DataFileException(itemsPath); }
            }
            var recycleIds = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var dto in _itemsData.RecycleBinItems)
            {
                if (!dto.IsPlatform.HasValue || !dto.Pin.HasValue)
                {
                    dto.IsPlatform ??= PlatformRecognition.IsPlatform(dto.Actions?.Main?.Path);
                    dto.Pin ??= dto.IsPlatform.Value;
                    normalized = true;
                }
                if (string.IsNullOrWhiteSpace(dto.RecycleId) || !recycleIds.Add(dto.RecycleId)) { _itemsInvalid = true; throw new DataFileException(itemsPath); }
            }
            if (normalized)
            {
                SaveItemsData();
            }
            LogService.Write("Config", "LoadConfigData End");
        }
        catch (Exception ex)
        {
            LogService.Write("Config", $"LoadConfigData failed", ex);
            _settings ??= new AppSettings();
            _itemsData ??= new ItemsData();
            LoadError = ex.Message;
        }
        }
    }

    public static void SaveAll()
    {
        if (_blockSaving)
        {
            LogService.Write("Config", "SaveAll blocked (migration pending)");
            throw new InvalidOperationException(Text.T("DataFile_MigrationRequired"));
        }
        LogService.Write("Config", "SaveAll Start");
        SaveSettingsData();
        if (_itemsInvalid) throw new DataFileException(ItemsFilePath);
        LogService.Write("Config", "SaveAll End");
    }

    public static bool TrySaveAll()
    {
        try { SaveAll(); return true; }
        catch (Exception ex) { LoadError = ex.Message; LogService.Write("Config", "Save failed; original preserved", ex); return false; }
    }

    public static void SaveSettings() => SaveSettingsData();

    private static void NormalizeSettingsFile()
    {
        try
        {
            if (string.IsNullOrEmpty(CurrentDataPath) || _settings == null) return;
            string path = Path.Combine(CurrentDataPath, SettingsFileName);
            if (!File.Exists(path)) return;
            string existingYaml = File.ReadAllText(path);
            bool needsSave = false;
            if (!existingYaml.Contains("appIconPath:")) needsSave = true;
            if (!existingYaml.Contains("appTitle:")) needsSave = true;
            if (!existingYaml.Contains("quickStart:")) needsSave = true;
            if (needsSave)
            {
                SaveSettingsData();
                LogService.Write("Config", "NormalizeSettingsFile added missing keys");
            }
        }
        catch (Exception ex) { LogService.Write("Config", "NormalizeSettingsFile failed", ex); }
    }

    private static void SaveSettingsData()
    {
        lock (ConfigPersistence.Gate)
        {
            if (string.IsNullOrEmpty(CurrentDataPath) || _settings == null) return;
            FollowStorageMode();
            using var lease = ConfigPersistence.Enter(CurrentDataPath);
            if (_blockSaving) throw new InvalidOperationException(Text.T("DataFile_MigrationRequired"));
            if (_settingsInvalid) throw new DataFileException(SettingsFilePath);
            var latest = ConfigPersistence.Read<AppSettings>(SettingsFilePath);
            var baseline = _settingsBaseline ?? new AppSettings();
            foreach (var property in typeof(AppSettings).GetProperties())
            {
                if (property.Name == nameof(AppSettings.GitHubToken)) continue;
                if (property.Name == nameof(AppSettings.Window))
                {
                    latest.Window ??= new();
                    foreach (var coordinate in typeof(WindowBoundsInfo).GetProperties())
                    {
                        object? proposed = coordinate.GetValue(_settings.Window ?? new());
                        object? before = coordinate.GetValue(baseline.Window ?? new());
                        if (!Equals(proposed, before)) coordinate.SetValue(latest.Window, proposed);
                    }
                    continue;
                }
                if (!ConfigPersistence.Equal(property.GetValue(_settings), property.GetValue(baseline)))
                    property.SetValue(latest, property.GetValue(_settings));
            }
            if (SharedGitHubCredentials && _memoryToken.Length != 0)
            {
                EricSoftServices.Clients.UpdateClient.ReadCredential(_memoryToken);
                latest.GitHubToken = "";
            }
            else if (!SharedGitHubCredentials && (_memoryToken != _tokenBaseline || (!string.IsNullOrEmpty(_memoryToken) && !string.IsNullOrEmpty(baseline.GitHubToken) && (baseline.GitHubToken.StartsWith("ghp_") || baseline.GitHubToken.StartsWith("github_pat_")))))
                latest.GitHubToken = EncryptToken(_memoryToken);
            string yaml = ConfigPersistence.Serializer.Serialize(latest);
            if (!File.Exists(SettingsFilePath) || File.ReadAllText(SettingsFilePath) != yaml) AtomicFile.Write(SettingsFilePath, yaml);
            _settings = latest;
            _settingsBaseline = ConfigPersistence.Clone(latest);
            _memoryToken = DecryptToken(latest.GitHubToken);
            _tokenBaseline = _memoryToken;
            LogService.Write("Config", "SaveSettingsData written");
        }
    }

    private static void FollowStorageMode()
    {
        if (_debugModeApplied) return;
        if (IsStorageModeLocked)
        {
            CurrentDataPath = SystemBasePath;
            return;
        }
        if (!File.Exists(StorageMigration.ModeFile)) return;
        string mode = File.ReadAllText(StorageMigration.ModeFile).Trim();
        if (mode == "system") CurrentDataPath = SystemBasePath;
        else if (mode == "portable") CurrentDataPath = PortableBasePath;
    }

    private static void SaveItemsData()
    {
        lock (ConfigPersistence.Gate)
        {
            if (string.IsNullOrEmpty(CurrentDataPath) || _itemsData == null) return;
            if (_itemsInvalid || _blockSaving) throw new DataFileException(ItemsFilePath);
            using var lease = ConfigPersistence.Enter(CurrentDataPath);
            string path = Path.Combine(CurrentDataPath, ItemsFileName);
            var serializer = new SerializerBuilder().Build();
            string yaml = serializer.Serialize(_itemsData);
            if (!Directory.Exists(CurrentDataPath)) Directory.CreateDirectory(CurrentDataPath);
            AtomicFile.Write(path, yaml);
            LogService.Write("Config", "SaveItemsData written");
        }
    }

    public static bool CloseAfterLaunch
    {
        get => _settings?.CloseAfterLaunch ?? false;
        set { if (_settings != null) { LogService.Write("Config", $"CloseAfterLaunch changed to={value}"); _settings.CloseAfterLaunch = value; } }
    }

    public static double IconSize
    {
        get => _settings?.IconSize ?? 118;
        set
        {
            if (!double.IsFinite(value) || value < AppSettings.MinimumIconSize || value > AppSettings.MaximumIconSize) throw new ArgumentOutOfRangeException(nameof(value), Text.Cli("ErrIconSize"));
            if (_settings != null) { LogService.Write("Config", $"IconSize changed to={value}"); _settings.IconSize = value; }
        }
    }

    public static bool QuickStart
    {
        get => _settings?.QuickStart ?? false;
        set { if (_settings != null) { LogService.Write("Config", $"QuickStart changed to={value}"); _settings.QuickStart = value; } }
    }

    public static string Language => _settings?.Language is "EN" or "Zh-CN" ? _settings.Language : Text.DetectSystemLanguage();

    public static string UpdateChannel
    {
        get => _settings?.UpdateChannel ?? "stable";
        set { if (_settings != null) { LogService.Write("Config", $"UpdateChannel set to={value}"); _settings.UpdateChannel = value; } }
    }

    public static string AppIconPath
    {
        get => _settings?.AppIconPath ?? "";
        set { if (_settings != null) { LogService.Write("Config", $"AppIconPath changed to={value}"); _settings.AppIconPath = value; } }
    }

    public static string AppTitle
    {
        get
        {
            string? title = _settings?.AppTitle;
            return string.IsNullOrWhiteSpace(title) ? "EricGameLauncher" : title;
        }
        set { if (_settings != null) { LogService.Write("Config", $"AppTitle changed to={value}"); _settings.AppTitle = value; } }
    }

    public static string GitHubToken
    {
        get
        {
            try
            {
                return SharedGitHubCredentials ? EricSoftServices.Clients.UpdateClient.ReadCredential(_memoryToken) : _memoryToken;
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or System.Security.SecurityException or System.ComponentModel.Win32Exception)
            {
                LogService.Write("Config", "Shared GitHub token unavailable", ex);
                return "";
            }
        }
        set
        {
            if (!string.Equals(_memoryToken, value, StringComparison.Ordinal))
            {
                _memoryToken = value ?? "";
                LogService.Write("Config", "GitHubToken changed");
            }
        }
    }

    private static bool SharedGitHubCredentials => !DebugPaths.IsDebug() && EricSoftServices.Clients.UpdateClient.IsInstalled;

    internal static void RejectGitHubToken(string value)
    {
        if (SharedGitHubCredentials)
        {
            if (EricSoftServices.Clients.UpdateClient.WriteCredential("", expected: value))
                LogService.Write("Config", "Shared GitHub token rejected and cleared");
            return;
        }
        if (GitHubToken == value) { GitHubToken = ""; SaveSettings(); }
    }

    public static bool IsSystemMode => CurrentDataPath == SystemBasePath;

    public static void SaveGitHubToken(string value)
    {
        if (SharedGitHubCredentials)
        {
            if (!EricSoftServices.Clients.UpdateClient.WriteCredential(value)) throw new InvalidDataException("Invalid GitHub token");
            LogService.Write("Config", "Shared GitHub token changed");
            return;
        }
        lock (ConfigPersistence.Gate)
        {
            string previous = _memoryToken;
            try
            {
                GitHubToken = value;
                SaveSettingsData();
            }
            catch
            {
                _memoryToken = previous;
                LogService.Write("Config", "Token save failed; previous in-memory value restored");
                throw;
            }
        }
    }

    public static async Task<bool> ReconstructMissingConfigAsync()
    {
        using (LogService.StartOperation("Config", "ReconstructMissingConfigAsync"))
        {
            if (_itemsData == null) return false;

            var items = _itemsData.Items ?? [];
            var recycleItems = _itemsData.RecycleBinItems ?? [];
            if (items.Count == 0 && recycleItems.Count == 0) return false;

            bool modified = false;
            LogService.Write("Config", "Reconstruct Start");
            foreach (var item in items.Concat(recycleItems))
            {
                bool itemChanged = false;

                string? exePath = item.Actions?.Main?.Path;
                if (string.IsNullOrEmpty(item.Platform) && !string.IsNullOrEmpty(exePath))
                {
                    try
                    {
                        var platform = await GamePlatformHelper.DetectPlatformAsync(exePath);
                        if (platform != null)
                        {
                            item.Platform = platform.PlatformName;
                            itemChanged = true;
                            LogService.Write("Config", $"Reconstruct Set platform: {item.Platform} {item.Title}");
                        }
                    }
                    catch (Exception ex)
                    {
                        LogService.Write("Config", $"Reconstruct Detect platform failed: {item.Title}", ex);
                    }
                }

                if (itemChanged) modified = true;
            }

            if (modified)
            {
                MutateItems((active, recycled) =>
                {
                    foreach (var recovered in items.Concat(recycleItems))
                    {
                        var target = active.Concat(recycled).FirstOrDefault(x => x.Id == recovered.Id && x.ExePath == recovered.Actions?.Main?.Path);
                        if (target != null && string.IsNullOrEmpty(target.Platform)) target.Platform = recovered.Platform;
                    }
                });
            }
            LogService.Write("Config", "Reconstruct End");
            return modified;
        }
    }

    public static async Task RefreshGlobalAsync(CancellationToken cancellationToken = default)
    {
        using (LogService.StartOperation("Config", "RefreshGlobalAsync"))
        {
            var sw = Stopwatch.StartNew();
            LogService.Write("Config", "RefreshGlobal Start");
            var items = LoadItems();
            var recycleItems = LoadRecycleBinItems();
            var allItems = items.Concat(recycleItems).ToList();
            LogService.Write("Config", $"RefreshGlobal AfterLoadItems {sw.ElapsedMilliseconds}ms");
            var rebuildTasks = new List<Task>();
            int successfulRebuilds = 0;
            using var iconConcurrency = new SemaphoreSlim(4);

            foreach (var item in allItems)
            {
                if (string.IsNullOrEmpty(item.IconPath) || !File.Exists(item.IconPath))
                {
                    rebuildTasks.Add(Task.Run(async () =>
                    {
                        await iconConcurrency.WaitAsync(cancellationToken);
                        try
                        {
                            cancellationToken.ThrowIfCancellationRequested();
                            string? sourcePath = item.ExePath;
                            string? resolvedPath = null;

                            if (SteamHelper.ExtractAppIdFromUrl(item.ExePath!) is int)
                                resolvedPath = SteamHelper.GetExecutableFromSteamUrl(item.ExePath!);
                            else if (GamePlatformHelper.DetectPlatform(item.ExePath!)?.PlatformName == "Epic Games")
                                resolvedPath = EpicGamesHelper.GetExecutableFromEpicUrl(item.ExePath!);
                            else if (!string.IsNullOrEmpty(item.ExePath) &&
                                        (item.ExePath.EndsWith(".lnk", StringComparison.OrdinalIgnoreCase) ||
                                            item.ExePath.EndsWith(".url", StringComparison.OrdinalIgnoreCase)))
                            {
                                if (File.Exists(item.ExePath))
                                {
                                    if (item.ExePath.EndsWith(".lnk", StringComparison.OrdinalIgnoreCase))
                                    {
                                        var info = ShortcutResolver.GetShortcutInfo(item.ExePath);
                                        if (info != null && !string.IsNullOrEmpty(info.TargetPath))
                                            resolvedPath = info.TargetPath;
                                    }
                                    else if (item.ExePath.EndsWith(".url", StringComparison.OrdinalIgnoreCase))
                                    {
                                        var info = ShortcutResolver.GetUrlFileInfo(item.ExePath);
                                        if (info != null && !string.IsNullOrEmpty(info.TargetPath))
                                            resolvedPath = info.TargetPath;
                                    }
                                }
                            }
                            else
                            {
                                resolvedPath = item.ExePath;
                            }

                            string? iconPath = null;
                            bool resolvedIsStoreApp = !string.IsNullOrEmpty(resolvedPath) &&
                                                        resolvedPath.StartsWith(LauncherConstants.UwpAppsFolderPrefix, StringComparison.OrdinalIgnoreCase);
                            bool sourceIsStoreApp = !string.IsNullOrEmpty(sourcePath) &&
                                                    sourcePath.StartsWith(LauncherConstants.UwpAppsFolderPrefix, StringComparison.OrdinalIgnoreCase);

                            if (!string.IsNullOrEmpty(resolvedPath) &&
                                (resolvedIsStoreApp || File.Exists(resolvedPath)))
                            {
                                iconPath = await IconHelper.GetIconPathAsync(resolvedPath, item.Id);
                                if (string.IsNullOrEmpty(iconPath) &&
                                    !string.IsNullOrEmpty(sourcePath) &&
                                    (sourceIsStoreApp || File.Exists(sourcePath)) &&
                                    sourcePath != resolvedPath)
                                {
                                    iconPath = await IconHelper.GetIconPathAsync(sourcePath, item.Id);
                                }
                            }
                            else if (!string.IsNullOrEmpty(sourcePath) &&
                                        (sourceIsStoreApp || File.Exists(sourcePath)))
                            {
                                iconPath = await IconHelper.GetIconPathAsync(sourcePath, item.Id);
                            }

                            if (!string.IsNullOrEmpty(iconPath))
                            {
                                Interlocked.Increment(ref successfulRebuilds);
                                item.IconPath = iconPath;
                            }
                        }
                        catch (Exception ex) { LogService.Write("Config", "RefreshGlobal rebuild task failed", ex); }
                        finally { iconConcurrency.Release(); }
                    }));
                }
            }

            if (rebuildTasks.Any())
            {
                LogService.Write("Config", $"RefreshGlobal BeforeRebuildAwait {sw.ElapsedMilliseconds}ms");
                await Task.WhenAll(rebuildTasks);
                LogService.Write("Config", $"RefreshGlobal AfterRebuildAwait {sw.ElapsedMilliseconds}ms");
                if (successfulRebuilds > 0)
                {
                    MutateItems((current, recycled) =>
                    {
                        foreach (var rebuilt in allItems)
                        {
                            var target = current.Concat(recycled).FirstOrDefault(x => x.Id == rebuilt.Id && x.ExePath == rebuilt.ExePath);
                            if (target != null && (string.IsNullOrEmpty(target.IconPath) || !File.Exists(target.IconPath)) && !string.IsNullOrEmpty(rebuilt.IconPath)) target.IconPath = rebuilt.IconPath;
                        }
                    }, false);
                }
            }

            DataChanged?.Invoke();
            LogService.Write("Config", $"RefreshGlobal AfterDataChanged {sw.ElapsedMilliseconds}ms");
        }
    }

    public static (int X, int Y, int Width, int Height) GetWindowBounds()
    {
        var bounds = _settings?.Window;
        if (bounds != null)
            return (bounds.X, bounds.Y, bounds.Width, bounds.Height);
        return (-1, -1, 950, 650);
    }

    public static void SetWindowBounds(int x, int y, int width, int height)
    {
        try { LogService.Write("Config", $"SetWindowBounds called x={x} y={y} w={width} h={height}"); } catch { }
        if (_settings != null)
        {
            _settings.Window = new WindowBoundsInfo { X = x, Y = y, Width = width, Height = height };
            try { LogService.Write("Config", "SetWindowBounds applied"); } catch { }
        }
    }

    public static string? SetSetting(string key, string value)
    {
        if (_blockSaving) return "ErrMigrationRequired";
        if (_settingsInvalid) throw new DataFileException(SettingsFilePath);
        if (_itemsInvalid) throw new DataFileException(ItemsFilePath);
        switch (key.ToLowerInvariant())
        {
            case "lang":
                if (value is not ("EN" or "Zh-CN" or "system")) return "ErrLang";
                _settings!.Language = value;
                break;
            case "launchmode":
                if (value != "single" && value != "double") return "ErrLaunchMode";
                LaunchMode = value;
                break;
            case "closeafterlaunch":
                if (value != "true" && value != "false") return "ErrCloseAfterLaunch";
                CloseAfterLaunch = bool.Parse(value);
                break;
            case "quickstart":
                if (value != "true" && value != "false") return "ErrQuickStart";
                if (!QuickStartService.SetEnabled(bool.Parse(value))) return "ErrQuickStartApply";
                return null;
            case "iconsize":
                if (!double.TryParse(value, System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out var iconSize)
                    || !double.IsFinite(iconSize) || iconSize < AppSettings.MinimumIconSize || iconSize > AppSettings.MaximumIconSize) return "ErrIconSize";
                IconSize = iconSize;
                break;
            case "updatechannel":
                if (value != "stable" && value != "latest") return "ErrUpdateChannel";
                UpdateChannel = value;
                break;
            case "githubtoken":
                SaveGitHubToken(value);
                return null;
            case "appiconpath":
                AppIconPath = value;
                break;
            case "apptitle":
                AppTitle = value;
                break;
            case "windowx":
                if (!int.TryParse(value, out var wx)) return "ErrWindowX";
                { var (_, y, w, h) = GetWindowBounds(); SetWindowBounds(wx, y, w, h); }
                break;
            case "windowy":
                if (!int.TryParse(value, out var wy)) return "ErrWindowY";
                { var (x, _, w, h) = GetWindowBounds(); SetWindowBounds(x, wy, w, h); }
                break;
            case "windowwidth":
                if (!int.TryParse(value, out var ww) || ww < 400) return "ErrWindowWidth";
                { var (x, y, _, h) = GetWindowBounds(); SetWindowBounds(x, y, ww, h); }
                break;
            case "windowheight":
                if (!int.TryParse(value, out var wh) || wh < 300) return "ErrWindowHeight";
                { var (x, y, w, _) = GetWindowBounds(); SetWindowBounds(x, y, w, wh); }
                break;
            default:
                return "ErrUnknownSetting";
        }

        SaveAll();
        if (key.Equals("lang", StringComparison.OrdinalIgnoreCase)) Text.Load(Language);
        LogService.Write("Config", $"SetSetting {key}={SensitiveText.SettingValue(key, value)}");
        return null;
    }

    private static string EncryptToken(string plainText)
    {
        if (string.IsNullOrEmpty(plainText))
            return string.Empty;
        byte[] plainBytes = Encoding.UTF8.GetBytes(plainText);
        byte[] cipherBytes = ProtectedData.Protect(plainBytes, TokenEntropy, DataProtectionScope.CurrentUser);
        return Convert.ToBase64String(cipherBytes);
    }

    private static string DecryptToken(string cipherText)
    {
        if (string.IsNullOrEmpty(cipherText))
            return string.Empty;
        try
        {
            byte[] cipherBytes = Convert.FromBase64String(cipherText);
            byte[] plainBytes = ProtectedData.Unprotect(cipherBytes, TokenEntropy, DataProtectionScope.CurrentUser);
            return Encoding.UTF8.GetString(plainBytes);
        }
        catch
        {
            return string.Empty;
        }
    }
}
