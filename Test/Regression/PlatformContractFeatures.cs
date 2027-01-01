using EricGameLauncher;

internal static class PlatformContractFeatures
{
    private sealed class Fixture() : PlatformPlugin("Fixture", "fixture")
    {
        public int Started;
        public int Stopped;
        public override void Initialize() => Started++;
        public override void Shutdown() => Stopped++;
        public override PlatformCapabilities Capabilities => PlatformCapabilities.None;
        public override int SettingsVersion => 2;
        public override IReadOnlyList<PlatformField> Fields => Enum.GetValues<PlatformField>();
        public override void Migrate(int fromVersion, Dictionary<string, string> values)
        {
            if (values.Remove("legacy", out var old)) values["depth"] = old;
        }
    }

    private sealed class MissingScanner() : PlatformPlugin("Broken", "broken") { }
    private sealed class BadMetadata() : PlatformPlugin("Throw", "throw")
    {
        public override PlatformCapabilities Capabilities => throw new InvalidOperationException();
    }

    internal static async Task RunAsync(Action<bool, string> check)
    {
        var plugins = PlatformPlugins.Register([
            new RegisterPlatformAttribute<BadMetadata>(1), new RegisterPlatformAttribute<MissingScanner>(2),
            new RegisterPlatformAttribute<Fixture>(3), new RegisterPlatformAttribute<Fixture>(4)]);
        check(plugins.Count == 1 && plugins[0] is Fixture, "Registration isolates bad metadata, missing implementations and duplicates");
        var plugin = (Fixture)plugins.Single();
        var contract = plugin.Contract;
        var label = contract.Fields.Single(field => field.Key == "roots").Label;
        check(label.Chinese.Contains(plugin.Name) && label.English.Contains(plugin.Name) &&
            !label.Localized.Contains("<ptn>"), "Registered name is substituted in both label translations");
        foreach (var error in Enum.GetValues<PlatformError>())
        {
            var message = PlatformMessages.Error(plugin, error);
            check(message.Contains(plugin.Name) && !message.Contains("<ptn>"), $"Standard error renders platform name: {error}");
        }
        var denied = await PlatformScan.RunAsync(["Steam"], scan: _ => throw new UnauthorizedAccessException("private-data"));
        check(denied.FailureCodes["Steam"] == PlatformError.AccessDenied && !denied.Failures["Steam"].Contains("private-data"),
            "Scan errors never expose exception details");
        PlatformRead failure = PlatformError.UnsupportedVersion;
        check(failure.Error == PlatformError.UnsupportedVersion && failure.Games == null, "Plugin can return an error without a message");
        var old = new PlatformSettings { Options = new() { ["legacy"] = "4", ["roots"] = @"C:\One;c:\one;C:\Two" } };
        var current = contract.Normalize(plugin, old);
        check(current.Version == 2 && current.Options["depth"] == "4" && old.Options.ContainsKey("legacy") &&
            current.Options["roots"] == @"C:\One;C:\Two" && current.Options.Count == 8, "Typed migration preserves source and fills defaults");
        foreach (var (key, value) in new[] { ("depth","11"), ("depth","2.5"), ("scale","NaN"), ("scale","2.01"),
            ("include","yes"), ("mode","b"), ("manifest","relative"), ("client","relative"), ("roots",@"C:\One;relative") })
        {
            var bad = contract.Defaults();
            bad.Options[key] = value;
            bool rejected = false;
            try { contract.Normalize(plugin, bad); }
            catch (InvalidDataException) { rejected = true; }
            check(rejected, $"Option rejected: {key}");
        }
        bool future = false;
        try { contract.Normalize(plugin, new PlatformSettings { Version = 3 }); }
        catch (InvalidDataException) { future = true; }
        check(future && contract.Defaults().Options["depth"] == "2", "Future versions are rejected and defaults remain unchanged");
        check(await PlatformService.ReadAsync(plugin, false, default) == null && plugin.Started == 0, "Non-scanner skips initialization");
        check(PlatformService.Call<int>(plugin, _ => throw new IOException(), -1) == -1, "Plugin failure uses safe fallback");
        var entered = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        var release = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        var work = plugin.Context.RunAsync(plugin, _ => { entered.SetResult(true); return release.Task; }, default);
        await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
        plugin.Context.Stop(plugin);
        check(plugin.Stopped == 0, "Shutdown waits for active work");
        release.SetResult(true);
        await work;
        check(plugin.Started == 1 && plugin.Stopped == 1, "Deferred shutdown runs once");
        using var cancellation = new CancellationTokenSource();
        cancellation.Cancel();
        bool cancelled = false;
        try { await plugin.Context.RunAsync(plugin, _ => Task.FromResult(true), cancellation.Token); }
        catch (OperationCanceledException) { cancelled = true; }
        check(cancelled && plugin.Started == 1, "Cancelled work never initializes the plugin");
    }
}
