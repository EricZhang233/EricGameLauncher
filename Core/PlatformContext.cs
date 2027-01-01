namespace EricGameLauncher;

internal sealed class PlatformContext(string option)
{
    private readonly object _gate = new();
    private readonly SemaphoreSlim _work = new(1, 1);
    private bool _started;
    private bool _initializing;
    private Task? _overdue;
    private bool _normalizing;
    private readonly object _settingsGate = new();
    private bool _stopping;
    private int _users;
    private PlatformPlugin _owner = null!;
    private PlatformSettings? _source;
    private PlatformSettings? _normalized;
    private bool _invalid;
    public void Attach(PlatformPlugin plugin) => _owner = plugin;

    public PlatformSettings Settings
    {
        get
        {
            var source = ConfigService.PlatformOptions(option);
            lock (_settingsGate)
            {
                if (_normalized != null && ReferenceEquals(_source, source)) return _normalized;
                if (_normalizing) throw new InvalidOperationException(option);
                _normalizing = true;
                try
                {
                    _normalized = _owner.Contract.Normalize(_owner, source);
                    _invalid = false;
                }
                catch (Exception ex)
                {
                    _invalid = true;
                    _normalized = _owner.Contract.Defaults();
                    _normalized.Enabled = false;
                    LogService.Write("Platform", option + " settings rejected", ex);
                }
                finally { _normalizing = false; }
                _source = source;
                return _normalized;
            }
        }
    }
    public bool InvalidSettings { get { _ = Settings; return _invalid; } }
    public string Get(PlatformField field) => Settings.Options[field.Key()];
    public bool GetBoolean(PlatformField field) => bool.Parse(Get(field));
    public int GetInteger(PlatformField field) => int.Parse(Get(field), System.Globalization.CultureInfo.InvariantCulture);
    public double GetNumber(PlatformField field) => double.Parse(Get(field), System.Globalization.CultureInfo.InvariantCulture);
    public string[] GetFolders(PlatformField field) => Get(field).Split(';', StringSplitOptions.RemoveEmptyEntries);

    public void Enter(PlatformPlugin plugin)
    {
        lock (_gate)
        {
            if (_stopping || _initializing || _overdue is { IsCompleted: false } || !plugin.Enabled)
                throw new OperationCanceledException(option);
            if (_started)
            {
                _users++;
                return;
            }
            _initializing = true;
        }
        bool ready = false;
        try
        {
            plugin.Initialize();
            ready = true;
        }
        finally
        {
            lock (_gate)
            {
                _initializing = false;
                _started = ready;
                if (ready) _users++;
                else _stopping = false;
            }
        }
        lock (_gate)
        {
            if (!_stopping) return;
            Leave(plugin);
            throw new OperationCanceledException(option);
        }
    }

    public void Leave(PlatformPlugin plugin)
    {
        lock (_gate)
        {
            _users--;
            if (_stopping && _users == 0) Stop(plugin);
        }
    }

    public void Stop(PlatformPlugin plugin)
    {
        lock (_gate)
        {
            if (_initializing || _users > 0) { _stopping = true; return; }
            if (!_started) return;
            _stopping = false;
            _started = false;
            try { plugin.Shutdown(); }
            catch (Exception ex) { LogService.Write("Platform", option + " shutdown failed", ex); }
        }
    }

    public async Task<T> RunAsync<T>(PlatformPlugin plugin, Func<CancellationToken, Task<T>> action, CancellationToken token)
    {
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
        timeout.CancelAfter(TimeSpan.FromSeconds(Math.Clamp(Settings.TimeoutSeconds, 1, 3600)));
        var ct = timeout.Token;
        try
        {
            lock (_gate)
                if (_overdue is { IsCompleted: false }) throw new TimeoutException(PlatformMessages.Error(plugin, PlatformError.Timeout));
            await _work.WaitAsync(ct).ConfigureAwait(false);
            var task = Task.Run(async () =>
            {
                try
                {
                    ct.ThrowIfCancellationRequested();
                    Enter(plugin);
                    try { return await action(ct).ConfigureAwait(false); }
                    finally { Leave(plugin); }
                }
                finally { _work.Release(); }
            });
            _ = task.ContinueWith(failed => LogService.Write("Platform", option + " operation failed", failed.Exception!),
                CancellationToken.None, TaskContinuationOptions.OnlyOnFaulted, TaskScheduler.Default);
            try { return await task.WaitAsync(ct).ConfigureAwait(false); }
            catch (OperationCanceledException) when (ct.IsCancellationRequested)
            {
                lock (_gate) if (!task.IsCompleted) _overdue = task;
                throw;
            }
        }
        catch (OperationCanceledException) when (!token.IsCancellationRequested && ct.IsCancellationRequested)
        {
            throw new TimeoutException(PlatformMessages.Error(plugin, PlatformError.Timeout));
        }
    }
}

public static partial class ConfigService
{
    private static readonly PlatformSettings DefaultPlatformSettings = new();
    internal static PlatformSettings PlatformOptions(string key) =>
        _settings?.Platforms?.GetValueOrDefault(key) ?? DefaultPlatformSettings;

    internal static void StorePlatformOptions(IReadOnlyDictionary<string, PlatformSettings> changes)
    {
        lock (ConfigPersistence.Gate)
        {
            FollowStorageMode();
            if (_settings == null || string.IsNullOrEmpty(CurrentDataPath)) throw new DataFileException(SettingsFilePath);
            var before = _settings.Platforms;
            var updated = new Dictionary<string, PlatformSettings>(before ?? new());
            foreach (var pair in changes) updated[pair.Key] = pair.Value;
            _settings.Platforms = updated;
            try { SaveSettingsData(); }
            catch { _settings.Platforms = before!; throw; }
        }
    }
}
