namespace EricGameLauncher;

public sealed record PlatformScanResult(List<ScannedGame> Games, IReadOnlySet<string> Completed, IReadOnlyDictionary<string, string> Failures, bool IncludeLocal)
{
    public IReadOnlySet<string> Requested { get; init; } = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
    public IReadOnlyDictionary<string, PlatformError> FailureCodes { get; init; } = new Dictionary<string, PlatformError>();
    public IEnumerable<string> Unavailable => Requested.Except(Completed, StringComparer.OrdinalIgnoreCase).Except(Failures.Keys, StringComparer.OrdinalIgnoreCase);
    public bool CanValidate(string platform) => Completed.Contains(platform) && !Failures.ContainsKey(platform);
}

public static partial class PlatformScan
{
    internal static IReadOnlyList<PlatformPlugin> Scanners { get; } =
        PlatformPlugins.All.Where(plugin => plugin.Supports(PlatformCapabilities.Scan)).ToList().AsReadOnly();
    public static readonly string[] Platforms = Scanners.Select(plugin => plugin.Name).ToArray();

    public static string Identity(string? path)
    {
        if (string.IsNullOrWhiteSpace(path)) return "";
        foreach (var plugin in PlatformPlugins.Supporting(PlatformCapabilities.Identity))
            if (PlatformService.Call<string?>(plugin, p => p.Identity(path), null) is string key) return key;
        return PathHashHelper.PathKey(path);
    }

    public static async Task<PlatformScanResult> RunAsync(IEnumerable<string>? requested = null, CancellationToken token = default,
        Func<string, Task<List<ScannedGame>>>? scan = null)
    {
        string[] scope = (requested ?? Platforms).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
        var games = new List<ScannedGame>();
        var completed = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var failures = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        var codes = new Dictionary<string, PlatformError>(StringComparer.OrdinalIgnoreCase);
        foreach (string platform in scope)
        {
            token.ThrowIfCancellationRequested();
            try
            {
                List<ScannedGame>? found;
                if (scan != null)
                    found = await scan(platform).WaitAsync(token);
                else
                {
                    var plugin = PlatformPlugins.Find(platform) ?? throw new ArgumentOutOfRangeException(nameof(requested));
                    found = await PlatformService.ReadAsync(plugin, false, token);
                }
                if (found == null) continue;
                token.ThrowIfCancellationRequested();
                games.AddRange(found.DistinctBy(game => Identity(game.ExePath)));
                completed.Add(platform);
            }
            catch (OperationCanceledException) when (token.IsCancellationRequested) { throw; }
            catch (Exception ex)
            {
                var code = PlatformMessages.Classify(ex);
                codes[platform] = code;
                failures[platform] = PlatformMessages.ErrorFor(platform, code);
                LogService.Write("Scan", $"{platform} incomplete ({code})", ex);
            }
        }
        LogService.Write("Scan", $"Requested={string.Join(',', scope)} completed={string.Join(',', completed)} failed={string.Join(',', failures.Keys)}");
        return new(games, completed, failures, requested == null) { Requested = scope.ToHashSet(StringComparer.OrdinalIgnoreCase), FailureCodes = codes };
    }
}
