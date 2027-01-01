namespace EricGameLauncher;

public static class PlatformRecognition
{
    private static readonly HashSet<string> Names = new(StringComparer.OrdinalIgnoreCase)
    {
        "EADesktop.exe",
        "Battle.net.exe", "GalaxyClient.exe", "UbisoftConnect.exe", "RiotClientServices.exe",
        "Heroic.exe", "Playnite.DesktopApp.exe", "Playnite.FullscreenApp.exe"
    };

    public static bool IsPlatform(string? command)
    {
        if (string.IsNullOrWhiteSpace(command)) return false;
        try
        {
            if (command.StartsWith(LauncherConstants.UwpAppsFolderPrefix, StringComparison.OrdinalIgnoreCase))
                return PlatformPlugins.Supporting(PlatformCapabilities.Manager).Any(plugin => PlatformService.Call(plugin, p => p.IsManager(command, ""), false));
            var (path, args) = ProcessRunner.SplitPath(Environment.ExpandEnvironmentVariables(command));
            if (path.EndsWith(".lnk", StringComparison.OrdinalIgnoreCase))
            {
                var info = ShortcutResolver.GetShortcutInfo(path);
                if (info == null) return false;
                path = string.IsNullOrEmpty(info.AUMID) ? info.TargetPath ?? "" : LauncherConstants.UwpAppsFolderPrefix + info.AUMID;
                args = info.Arguments ?? "";
            }
            if (args.Contains("--launch-product", StringComparison.OrdinalIgnoreCase) || args.Contains("-applaunch", StringComparison.OrdinalIgnoreCase) || args.Contains("/gameId", StringComparison.OrdinalIgnoreCase)) return false;
            if (Names.Contains(Path.GetFileName(path)) || PlatformPlugins.Supporting(PlatformCapabilities.Manager).Any(plugin => PlatformService.Call(plugin, p => p.IsManager(path, args), false))) return true;
            path = Path.GetFullPath(path).Replace('/', '\\');
            string name = Path.GetFileName(path);
            if (name.Equals("launcher.exe", StringComparison.OrdinalIgnoreCase))
                return new[] { "\\Rockstar Games\\Launcher\\", "\\HoYoPlay\\", "\\米哈游启动器\\" }.Any(x => path.Contains(x, StringComparison.OrdinalIgnoreCase));
            return false;
        }
        catch (Exception ex) { LogService.Write("Platform", "Platform recognition failed", ex); return false; }
    }
}
