namespace EricGameLauncher;

internal static class PlatformService
{
    static PlatformService()
    {
        AppDomain.CurrentDomain.ProcessExit += (_, _) =>
        {
            foreach (var plugin in PlatformPlugins.All) plugin.Context.Stop(plugin);
        };
    }

    public static T Call<T>(PlatformPlugin plugin, Func<PlatformPlugin, T> action, T fallback,
        [System.Runtime.CompilerServices.CallerMemberName] string operation = "")
    {
        if (!plugin.Enabled) return fallback;
        try
        {
            plugin.Context.Enter(plugin);
            try { return action(plugin); }
            finally { plugin.Context.Leave(plugin); }
        }
        catch (Exception ex)
        {
            LogService.Write("Platform", $"{plugin.Name} {operation} failed", ex);
            return fallback;
        }
    }

    public static bool Matches(ScannedGame game, string key, HashSet<string> identities, List<AppItem> items)
    {
        if (key.Length == 0) return false;
        if (identities.Contains(key)) return true;
        var plugin = PlatformPlugins.Active(game.PlatformBadge);
        return plugin != null && Call(plugin, p => items.Any(item => p.MatchesExisting(game, item.ExePath, key)), false);
    }

    public static async Task<List<ScannedGame>?> ReadAsync(PlatformPlugin plugin, bool deletion, CancellationToken token)
    {
        if (!plugin.Enabled || !plugin.Supports(PlatformCapabilities.Scan) ||
            deletion && !plugin.Supports(PlatformCapabilities.Validation)) return null;
        return await plugin.Context.RunAsync<List<ScannedGame>?>(plugin, async ct =>
        {
            var availability = plugin.Supports(PlatformCapabilities.Installation) ? plugin.Probe() : PlatformAvailability.Unknown;
            if (availability is PlatformAvailability.Missing or PlatformAvailability.Disabled) return null;
            if (availability == PlatformAvailability.Failed) throw new PlatformException(PlatformError.LibraryUnavailable);
            var read = await (deletion ? plugin.ReadForDeletionAsync(ct) : plugin.ScanAsync(ct)).ConfigureAwait(false);
            ct.ThrowIfCancellationRequested();
            if (read.Error == PlatformError.NotInstalled) return null;
            if (read.Error is { } error) throw new PlatformException(error);
            var games = read.Games ?? throw new PlatformException(PlatformError.Unknown);
            plugin.PrepareGames(games);
            return games;
        }, token).ConfigureAwait(false);
    }

    public static async Task<PlatformStatus> StatusAsync(PlatformPlugin plugin, bool probe, CancellationToken token)
    {
        var settings = plugin.Context.Settings;
        var status = new PlatformStatus(plugin.Name, plugin.Option, settings.Enabled, settings.TimeoutSeconds,
            plugin.Contract.Flags.ToString(), settings.Enabled ? PlatformAvailability.Unknown : PlatformAvailability.Disabled, [],
            plugin.Context.InvalidSettings ? PlatformMessages.Error(plugin, PlatformError.ConfigurationUnavailable) : null,
            Options(plugin).Options, settings.Version, plugin.Contract.Fields,
            plugin.Context.InvalidSettings ? PlatformError.ConfigurationUnavailable : null);
        if (!probe || !settings.Enabled) return status;
        try
        {
            return await plugin.Context.RunAsync(plugin, ct =>
            {
                var availability = plugin.Supports(PlatformCapabilities.Installation) ? plugin.Probe() : PlatformAvailability.Unknown;
                ct.ThrowIfCancellationRequested();
                if (availability == PlatformAvailability.Failed) throw new PlatformException(PlatformError.LibraryUnavailable);
                string[] roots = !plugin.Supports(PlatformCapabilities.Libraries) || availability == PlatformAvailability.Missing ? [] :
                    plugin.DiscoverLibraries().Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
                return Task.FromResult(status with { Availability = availability, Libraries = roots });
            }, token);
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { throw; }
        catch (Exception ex)
        {
            LogService.Write("Platform", plugin.Name + " probe failed", ex);
            var code = PlatformMessages.Classify(ex);
            return status with { Availability = PlatformAvailability.Failed, ErrorCode = code, Error = PlatformMessages.Error(plugin, code) };
        }
    }

    public static PlatformSettings Options(PlatformPlugin plugin)
    {
        var current = plugin.Context.Settings;
        return new PlatformSettings
        {
            Version = current.Version,
            Enabled = current.Enabled,
            TimeoutSeconds = current.TimeoutSeconds,
            Options = new(current.Options)
        };
    }

    public static void Set(string assignment)
    {
        var pair = assignment.Split('=', 2);
        var parts = pair[0].Split('.', 2);
        var plugin = PlatformPlugins.All.FirstOrDefault(p => p.Option == parts[0]);
        if (pair.Length != 2 || parts.Length != 2 || plugin == null)
            throw new ArgumentException(Text.T("Platform_InvalidSettings"));
        if (plugin.Context.InvalidSettings) throw new InvalidDataException(PlatformMessages.Error(plugin, PlatformError.ConfigurationUnavailable));
        var settings = Options(plugin);
        if (parts[1] == "enabled" && bool.TryParse(pair[1], out var enabled)) settings.Enabled = enabled;
        else if (parts[1] == "timeout" && int.TryParse(pair[1], out var timeout)) settings.TimeoutSeconds = timeout;
        else if (settings.Options.ContainsKey(parts[1])) settings.Options[parts[1]] = pair[1];
        else throw new ArgumentException(Text.T("Platform_InvalidSettings"));
        Configure(new Dictionary<string, PlatformSettings> { [plugin.Option] = settings });
    }

    public static void Reset(string option)
    {
        var plugin = PlatformPlugins.All.FirstOrDefault(p => p.Option == option) ??
            throw new ArgumentException(Text.T("Platform_InvalidSettings"));
        Configure(new Dictionary<string, PlatformSettings> { [option] = plugin.Contract.Defaults() }, new HashSet<string> { option });
    }

    public static void Configure(IReadOnlyDictionary<string, PlatformSettings> drafts, IReadOnlySet<string>? reset = null)
    {
        var changes = new Dictionary<string, PlatformSettings>();
        foreach (var (option, draft) in drafts)
        {
            var plugin = PlatformPlugins.All.FirstOrDefault(p => p.Option == option) ??
                throw new ArgumentException(Text.T("Platform_InvalidSettings"));
            var force = reset?.Contains(option) == true;
            if (!force && ConfigPersistence.Equal(draft, Options(plugin))) continue;
            if (!force && plugin.Context.InvalidSettings)
                throw new InvalidDataException(PlatformMessages.Error(plugin, PlatformError.ConfigurationUnavailable));
            try { changes[option] = plugin.Contract.Normalize(plugin, draft); }
            catch (Exception ex)
            {
                LogService.Write("Platform", option + " validation failed", ex);
                throw new ArgumentException(PlatformMessages.Error(plugin, PlatformError.InvalidConfiguration), ex);
            }
        }
        if (changes.Count == 0) return;
        ConfigService.StorePlatformOptions(changes);
        foreach (var plugin in PlatformPlugins.All.Where(p => changes.ContainsKey(p.Option)))
        {
            plugin.Context.Stop(plugin);
            LogService.Write("Platform", $"{plugin.Name} enabled={plugin.Enabled} timeout={plugin.Context.Settings.TimeoutSeconds}");
        }
    }
}
