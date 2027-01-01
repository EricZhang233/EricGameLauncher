namespace EricGameLauncher;

internal abstract class PlatformPlugin(string name, string option, string protocol = "", string? manager = null)
{
    public string Name { get; } = name;
    public string Option { get; } = option;
    internal PlatformContext Context { get; } = new(option);
    internal PlatformContract Contract { get; private set; } = null!;
    internal bool HasDefaultManager => !string.IsNullOrEmpty(manager);
    internal void Register()
    {
        Contract = PlatformContract.Create(this);
        Context.Attach(this);
    }
    internal bool Supports(PlatformCapabilities flag) => Contract.Flags.HasFlag(flag);
    public bool Enabled => Context.Settings.Enabled;
    public virtual PlatformCapabilities Capabilities => PlatformCapabilities.Scan;
    public virtual void Initialize() { }
    public virtual void Shutdown() => ClearCache();
    public virtual IReadOnlyList<PlatformField> Fields => [];
    public virtual int SettingsVersion => 1;
    public virtual void Migrate(int fromVersion, Dictionary<string, string> values) => throw new InvalidDataException(Option);
    public virtual bool AcceptOption(PlatformField field, string value) => true;
    public virtual PlatformAvailability Probe() => PlatformAvailability.Unknown;
    public virtual IEnumerable<string> DiscoverLibraries() => [];
    public virtual bool IsManager(string path, string arguments) => false;
    public virtual string LaunchTarget(string path) => path;
    public virtual bool? IsLocalTargetInstalled(string path) => null;
    public virtual GamePlatformInfo? Detect(string path) =>
        protocol.Length > 0 && path.StartsWith(protocol, StringComparison.OrdinalIgnoreCase)
            ? new() { PlatformName = Name, UrlProtocol = protocol, DefaultLauncherPath = manager }
            : null;

    public virtual Task<GamePlatformInfo?> DetectAsync(string path, CancellationToken token) => Task.FromResult(Detect(path));
    public virtual string? ConfirmedManager(string path) => null;
    public virtual bool HandlesExecutable(string path, bool shortcut) => false;
    public virtual string? ResolveExecutable(string path) => null;
    public virtual string? Identity(string path) => null;
    public virtual bool MatchesAlternative(ScannedGame game, string? command) => false;
    public virtual bool MatchesExisting(ScannedGame game, string? command, string key) =>
        MatchesAlternative(game, command);
    public virtual void ClearCache() { }
    public virtual Task<PlatformRead> ScanAsync(CancellationToken token) => Task.FromResult<PlatformRead>(PlatformError.UnsupportedVersion);
    public virtual Task<PlatformRead> ReadForDeletionAsync(CancellationToken token) => ScanAsync(token);

    public void PrepareGames(List<ScannedGame> games)
    {
        foreach (var game in games)
        {
            if (string.IsNullOrWhiteSpace(game.ExePath) || string.IsNullOrWhiteSpace(game.Title))
                throw new InvalidDataException(Name);
            game.PlatformBadge = Name;
        }
    }

    public virtual GameValidity Validate(string path, IReadOnlyList<ScannedGame> games, bool includeLocal) =>
        GameValidity.Unknown;
}

internal abstract class ManifestPlatform(string name, string option, string protocol, string? manager = null)
    : PlatformPlugin(name, option, protocol, manager)
{
    public override PlatformCapabilities Capabilities => PlatformCapabilities.Scan | PlatformCapabilities.Validation |
        PlatformCapabilities.Libraries | PlatformCapabilities.Identity | PlatformCapabilities.Installation;
    public abstract List<ScannedGame> ReadLibrary(string directory, CancellationToken token);
    public override Task<PlatformRead> ScanAsync(CancellationToken token)
    {
        var games = new List<ScannedGame>();
        bool found = false;
        foreach (var directory in DiscoverLibraries().Distinct(StringComparer.OrdinalIgnoreCase))
        {
            token.ThrowIfCancellationRequested();
            games.AddRange(ReadLibrary(directory, token));
            found = true;
        }
        return Task.FromResult(PlatformRead.FromLibrary(found ? games : null));
    }

    public override GameValidity Validate(string path, IReadOnlyList<ScannedGame> games, bool includeLocal)
    {
        string? key = Identity(path);
        if (string.IsNullOrEmpty(key)) return Path.IsPathFullyQualified(path) ? ScanService.LocalValidity(path) : GameValidity.Unknown;
        return games.Any(game => game.PlatformBadge == Name && Identity(game.ExePath) == key)
            ? GameValidity.Valid : GameValidity.Invalid;
    }
}
