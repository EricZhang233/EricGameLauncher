using System.Diagnostics;
using System.IO;
using System.Reflection;
using updater.cfgver;

namespace EricGameLauncher;

public static class MigrationService
{
    internal static bool CheckStartupStorage()
    {
        if (ConfigService.IsDebugStorage) return false;
        string? portable = ConfigService.PortableMigrationRoot;
        var history = portable == null ? StoragePaths.GlobalHistory : StoragePaths.PortableHistory(portable);
        string latest = history[^1];
        int version = ConfigService.CurrentConfigVersion;
        if (StorageDocuments.IsUsable(latest, version)) return false;
        if (!StoragePaths.HasPendingPromotion(latest)
            && !history.Take(history.Count - 1).Any(StorageDocuments.HasSplitFiles)) return false;

        using var operation = LogService.StartOperation("Migration", "Startup storage");
        int result = RunComponent("--startup-storage", portableRoot: portable);
        if (result == StoragePaths.RestartRequired) return true;
        if (result != 0)
        {
            LogService.Write("Migration", $"Startup storage migration failed with code {result}");
            throw new DataFileException(latest);
        }
        return false;
    }

    internal static Process RestartCurrentProcess(IEnumerable<string> arguments)
    {
        string executable = Environment.ProcessPath ?? throw new InvalidOperationException("Process executable is unavailable.");
        var start = new ProcessStartInfo(executable) { UseShellExecute = false, WorkingDirectory = Environment.CurrentDirectory };
        if (Path.GetFileNameWithoutExtension(executable).Equals("dotnet", StringComparison.OrdinalIgnoreCase))
            start.ArgumentList.Add(Assembly.GetEntryAssembly()?.Location ?? throw new InvalidOperationException("Entry assembly is unavailable."));
        foreach (string argument in arguments) start.ArgumentList.Add(argument);
        return Process.Start(start) ?? throw new IOException("The application could not be restarted.");
    }

    public static async Task RunMigrationAsync()
    {
        using var operation = LogService.StartOperation("Migration", "Run");
        string configPath = ConfigService.ItemsFilePath;
        try
        {
            await Task.Run(() => UpgradeConfiguration(configPath));
            ConfigService.Reload();
            if (ConfigService.RequiresMigration || ConfigService.LoadError != null)
                throw new DataFileException(configPath);
            LogService.Write("Migration", "CfgUpdater migration completed");
        }
        catch (Exception ex)
        {
            LogService.Write("Migration", "CfgUpdater migration failed", ex, null, LogService.LogLevel.Error);
            if (ex is DataFileException) throw;
            throw new DataFileException(configPath, ex);
        }
    }

    private static void UpgradeConfiguration(string configPath)
    {
        int result = RunComponent(configPath, Path.GetDirectoryName(configPath)!);
        if (result != 0) throw new IOException($"CfgUpdater exited with code {result}");
    }

    private static int RunComponent(string operation, string? configDirectory = null, string? portableRoot = null)
    {
        string tempDir = Path.Combine(ConfigService.SystemCachePath, "updater.cfgver");
        using var payloadLease = ConfigPersistence.Enter(tempDir);
        using var configLease = configDirectory == null ? null : ConfigPersistence.Enter(configDirectory);
        Directory.CreateDirectory(tempDir);

        const string prefix = "EricGameLauncher.updater.cfgver.";
        var assembly = Assembly.GetExecutingAssembly();
        foreach (string resource in assembly.GetManifestResourceNames())
        {
            if (!resource.StartsWith(prefix, StringComparison.Ordinal)) continue;
            using var stream = assembly.GetManifestResourceStream(resource);
            if (stream == null) continue;
            using var file = File.Create(Path.Combine(tempDir, resource[prefix.Length..]));
            stream.CopyTo(file);
        }

        var start = new ProcessStartInfo
        {
            FileName = Path.Combine(tempDir, "updater.cfgver.exe"),
            WorkingDirectory = tempDir,
            CreateNoWindow = true,
            UseShellExecute = false
        };
        start.ArgumentList.Add(operation);
        start.ArgumentList.Add("--target-version");
        start.ArgumentList.Add(ConfigService.CurrentConfigVersion.ToString(System.Globalization.CultureInfo.InvariantCulture));
        if (portableRoot != null)
        {
            start.ArgumentList.Add("--portable-root");
            start.ArgumentList.Add(portableRoot);
        }
        using var process = Process.Start(start) ?? throw new IOException("CfgUpdater process could not be started");
        process.WaitForExit();
        return process.ExitCode;
    }

}
