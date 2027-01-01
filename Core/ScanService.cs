namespace EricGameLauncher;

public sealed record ScanActionResult(int Changed, IReadOnlyList<string> CompletedPaths);

public static partial class ScanService
{
    public static async Task<List<ScannedGame>> ScanAllAsync(CancellationToken cancellationToken = default)
    {
        var result = await PlatformScan.RunAsync(token: cancellationToken);
        return result.Games;
    }

    public static (List<ScannedGame> newGames, List<ScannedGame> existingGames) Classify(
        List<ScannedGame> scannedGames, List<AppItem> allItems)
    {
        var existingGames = new List<ScannedGame>();
        var newGames = new List<ScannedGame>();

        if (scannedGames == null) return (newGames, existingGames);

        var identities = allItems.Select(item => PlatformScan.Identity(item.ExePath)).ToHashSet(StringComparer.Ordinal);
        foreach (var game in scannedGames)
        {
            string gameNorm = PlatformScan.Identity(game.ExePath);
            bool exists = PlatformService.Matches(game, gameNorm, identities, allItems);

            if (exists) existingGames.Add(game);
            else newGames.Add(game);
        }

        return (newGames, existingGames);
    }

    public static (List<ScannedGame> Invalid, List<ScannedGame> Unverified) ValidateGames(List<AppItem> items, PlatformScanResult result)
    {
        var invalid = new List<ScannedGame>();
        var unverified = new List<ScannedGame>();
        foreach (var item in items)
        {
            var platform = item.PlatformName;
            var plugin = PlatformPlugins.Find(platform);
            if (plugin != null && !result.Requested.Contains(plugin.Name) && !result.Completed.Contains(plugin.Name)) continue;
            if (plugin == null && !result.IncludeLocal) continue;
            var validity = Validate(item, result);
            if (validity == GameValidity.Invalid) invalid.Add(FromLibraryItem(item, plugin?.Name ?? "User"));
            else if (validity == GameValidity.Unknown && plugin != null) unverified.Add(FromLibraryItem(item, plugin.Name));
        }
        return (invalid, unverified);
    }

    public static List<ScannedGame> FindUnverifiedGames(List<AppItem> items, PlatformScanResult result) =>
        ValidateGames(items, result).Unverified;

    public static List<ScannedGame> FindInvalidGames(List<AppItem> items, PlatformScanResult result) =>
        ValidateGames(items, result).Invalid;

    internal static GameValidity Validate(AppItem item, PlatformScanResult result)
    {
        var plugin = PlatformPlugins.Find(item.PlatformName);
        if (string.IsNullOrWhiteSpace(item.ExePath)) return GameValidity.Unknown;
        if (plugin == null)
        {
            if (!string.IsNullOrEmpty(item.Platform) && !item.Platform.Equals("User", StringComparison.OrdinalIgnoreCase))
                return GameValidity.Unknown;
            return result.IncludeLocal ? LocalValidity(item.ExePath) : GameValidity.Unknown;
        }
        if (!plugin.Enabled || !plugin.Supports(PlatformCapabilities.Validation) || !result.CanValidate(plugin.Name)) return GameValidity.Unknown;
        if (IsFileOrDirectoryExists(item.ExePath)) return GameValidity.Valid;
        return PlatformService.Call(plugin, p => p.Validate(item.ExePath, result.Games, result.IncludeLocal), GameValidity.Unknown);
    }

    internal static GameValidity LocalValidity(string path)
    {
        try { return IsUserLaunchTargetInvalid(path) ? GameValidity.Invalid : GameValidity.Valid; }
        catch (Exception ex)
        {
            LogService.Write("Scan", "Local validation failed", ex);
            return GameValidity.Unknown;
        }
    }

    public static bool IsUserLaunchTargetInvalid(string? rawPath)
    {
        if (string.IsNullOrWhiteSpace(rawPath)) return false;

        string path = Environment.ExpandEnvironmentVariables(rawPath.Trim());

        foreach (var plugin in PlatformPlugins.Supporting(PlatformCapabilities.Validation))
            if (PlatformService.Call<bool?>(plugin, p => p.IsLocalTargetInstalled(path), null) is bool installed) return !installed;

        if (path.Contains("://", StringComparison.OrdinalIgnoreCase))
            return false;

        if (File.Exists(path) || Directory.Exists(path))
            return false;

        var (filePath, _) = ProcessRunner.SplitPath(path);
        if (!string.IsNullOrWhiteSpace(filePath))
        {
            string resolved = Environment.ExpandEnvironmentVariables(filePath.Trim());
            if (File.Exists(resolved) || Directory.Exists(resolved))
                return false;
        }

        if (path.EndsWith(".lnk", StringComparison.OrdinalIgnoreCase) ||
            path.EndsWith(".url", StringComparison.OrdinalIgnoreCase) ||
            path.EndsWith(".bat", StringComparison.OrdinalIgnoreCase) ||
            path.EndsWith(".cmd", StringComparison.OrdinalIgnoreCase) ||
            path.EndsWith(".ps1", StringComparison.OrdinalIgnoreCase))
            return !File.Exists(path);

        if (path.Contains(".exe", StringComparison.OrdinalIgnoreCase))
        {
            int exeIndex = path.IndexOf(".exe", StringComparison.OrdinalIgnoreCase) + 4;
            string exeCandidate = path.Substring(0, exeIndex).Trim('\"', ' ', '\'');
            return !File.Exists(exeCandidate);
        }

        return false;
    }

    private static async Task<PlatformScanResult> RecheckLibrariesAsync(List<ScannedGame> games, CancellationToken token)
    {
        var completed = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var installed = new List<ScannedGame>();
        var failures = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var name in games.Select(game => game.PlatformBadge).Distinct(StringComparer.OrdinalIgnoreCase))
        {
            var plugin = PlatformPlugins.Find(name);
            if (plugin == null) continue;
            try
            {
                var library = await PlatformService.ReadAsync(plugin, true, token).ConfigureAwait(false);
                if (library == null) continue;
                installed.AddRange(library);
                completed.Add(plugin.Name);
            }
            catch (OperationCanceledException) when (token.IsCancellationRequested) { throw; }
            catch (Exception ex)
            {
                failures[name] = PlatformMessages.Error(plugin, PlatformMessages.Classify(ex));
                LogService.Write("Scan", name + " deletion check failed", ex);
            }
        }
        return new(installed, completed, failures, true);
    }

    public static int DeleteInvalidGames(List<ScannedGame> games) => DeleteInvalidGamesDetailed(games).Changed;

    public static ScanActionResult DeleteInvalidGamesDetailed(List<ScannedGame> games) =>
        DeleteInvalidGamesAsync(games, CancellationToken.None).GetAwaiter().GetResult();

    public static async Task<ScanActionResult> DeleteInvalidGamesAsync(List<ScannedGame> games, CancellationToken token)
    {
        using (LogService.StartOperation("Scan", "DeleteInvalidGames"))
        {
            var processedIds = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var validation = await RecheckLibrariesAsync(games, token).ConfigureAwait(false);
            token.ThrowIfCancellationRequested();
            var idsToRemove = new List<string>();

            foreach (var game in games)
            {
                if (string.IsNullOrEmpty(game.ItemId) || !processedIds.Add(game.ItemId)) continue;

                var item = ItemService.FindItem(game.ItemId, null);
                if (item == null) continue;

                if (Validate(item, validation) != GameValidity.Invalid)
                    continue;

                idsToRemove.Add(item.Id);
            }

            token.ThrowIfCancellationRequested();
            var removedPaths = new List<string>();
            int removed = ItemService.RemoveItems(idsToRemove, item =>
            {
                var candidate = games.First(x => x.ItemId == item.Id);
                if (PlatformScan.Identity(candidate.ExePath) != PlatformScan.Identity(item.ExePath) ||
                    Validate(item, validation) != GameValidity.Invalid) return false;
                removedPaths.Add(candidate.ExePath);
                return true;
            });
            LogService.Write("Scan", $"DeleteInvalidGames removed={removed}");
            return new(removed, removedPaths);
        }
    }

    private static bool IsFileOrDirectoryExists(string? rawPath)
    {
        if (string.IsNullOrWhiteSpace(rawPath)) return false;
        try
        {
            string expandedPath = Environment.ExpandEnvironmentVariables(rawPath);
            return File.Exists(expandedPath) || Directory.Exists(expandedPath);
        }
        catch { return false; }
    }

    private static ScannedGame FromLibraryItem(AppItem i, string? badge)
    {
        return new ScannedGame
        {
            Title = i.Title ?? "Unknown",
            ExePath = i.ExePath ?? string.Empty,
            PlatformBadge = badge ?? "",
            ItemId = i.Id
        };
    }
}
