namespace EricGameLauncher;

public static class GamePlatformHelper
{
    public static GamePlatformInfo? DetectPlatform(string url)
    {
        if (string.IsNullOrEmpty(url)) return null;
        foreach (var plugin in PlatformPlugins.Enabled)
            if (PlatformService.Call<GamePlatformInfo?>(plugin, p => p.Detect(url), null) is { } info)
            {
                info.PlatformName = plugin.Name;
                return info;
            }
        return null;
    }

    public static async Task<GamePlatformInfo?> DetectPlatformAsync(string url)
    {
        if (string.IsNullOrEmpty(url)) return null;
        foreach (var plugin in PlatformPlugins.Enabled)
        {
            try
            {
                if (await plugin.Context.RunAsync(plugin, ct => plugin.DetectAsync(url, ct), CancellationToken.None) is { } info)
                {
                    info.PlatformName = plugin.Name;
                    return info;
                }
            }
            catch (Exception ex) { LogService.Write("Platform", plugin.Name + " async detection failed", ex); }
        }
        return null;
    }

    public static bool TryResolveExecutable(string? path, out string? executable, bool shortcut = false)
    {
        executable = null;
        if (string.IsNullOrEmpty(path)) return false;
        var plugin = PlatformPlugins.Supporting(PlatformCapabilities.Executable).FirstOrDefault(candidate => PlatformService.Call(candidate, p => p.HandlesExecutable(path, shortcut), false));
        if (plugin == null) return false;
        executable = PlatformService.Call<string?>(plugin, p => p.ResolveExecutable(path), null);
        return true;
    }

    public static string? ManagerDisplayName(string path, string? confirmedPlatform)
    {
        var plugin = PlatformPlugins.Active(confirmedPlatform);
        return plugin?.Supports(PlatformCapabilities.Manager) == true && PlatformService.Call<string?>(plugin, p => p.ConfirmedManager(path), null) != null
            ? plugin.Name : DetectPlatform(path)?.PlatformName;
    }

    public static bool IsSupportedPlatformUrl(string url)
    {
        try { LogService.Write("Platform", $"IsSupportedPlatformUrl called url={url}"); } catch { }
        return DetectPlatform(url) != null;
    }


    public static string? GetRuntimeManagerPath(string? mgrPath, string? exePath, string? confirmedPlatform = null)
    {
        LogService.Write("Platform", $"GetRuntimeManagerPath Start mgrPath={mgrPath} exePath={exePath}");
        if (!string.IsNullOrEmpty(mgrPath))
        {
            LogService.Write("Platform", "GetRuntimeManagerPath returning custom mgrPath");
            return mgrPath;
        }
        if (string.IsNullOrEmpty(exePath))
        {
            LogService.Write("Platform", "GetRuntimeManagerPath aborted: empty exePath");
            return null;
        }

        if (PlatformPlugins.Active(confirmedPlatform) is { } plugin && plugin.Supports(PlatformCapabilities.Manager) &&
            PlatformService.Call<string?>(plugin, p => p.ConfirmedManager(exePath), null) is string manager)
            return manager;

        var platform = DetectPlatform(exePath);
        if (platform != null && PlatformPlugins.Active(platform.PlatformName)?.Supports(PlatformCapabilities.Manager) == true && !string.IsNullOrEmpty(platform.DefaultLauncherPath)) return platform.DefaultLauncherPath;

        return null;
    }

    public static string? GetPlatformDisplayName(string url)
    {
        try { LogService.Write("Platform", $"GetPlatformDisplayName called url={url}"); } catch { }
        return DetectPlatform(url)?.PlatformName;
    }

}
