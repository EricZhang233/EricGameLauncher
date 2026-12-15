namespace updater.cfgver;

internal static class StartupStorageMigration
{
    internal static bool Migrate(IReadOnlyList<string> dataHistory, IReadOnlyList<string> cacheHistory,
        int version, Action<string> log)
    {
        string latest = dataHistory[^1];
        if (StorageDocuments.IsUsable(latest, version)) return false;

        var locks = new List<Mutex>();
        try
        {
            foreach (string path in dataHistory.Distinct(StringComparer.OrdinalIgnoreCase)
                .Order(StringComparer.OrdinalIgnoreCase))
            {
                var mutex = StoragePaths.DataMutex(path);
                try
                {
                    try
                    {
                        if (!mutex.WaitOne(TimeSpan.FromSeconds(20))) throw new TimeoutException("Configuration directory is in use.");
                    }
                    catch (AbandonedMutexException) { }
                    locks.Add(mutex);
                }
                catch { mutex.Dispose(); throw; }
            }

            if (StorageDocuments.IsUsable(latest, version)) return false;
            string staging = StoragePaths.StagingDirectory(latest);
            if (StoragePaths.HasPendingPromotion(latest))
            {
                if (!IsPlainDirectory(staging) || !StorageDocuments.IsUsable(staging, version))
                    throw new IOException("Prepared configuration migration could not be recovered.");
                Promote(staging, latest, log);
                log($"StartupStorage resumed a prepared migration to {latest}");
                return true;
            }
            foreach (string previous in dataHistory.Reverse().Skip(1))
            {
                if (!Directory.Exists(previous)) continue;
                if (!IsPlainDirectory(previous) || !IsPlainDirectory(Path.GetDirectoryName(previous)!))
                {
                    log($"StartupStorage ignored redirected directory {previous}");
                    continue;
                }

                if (!StorageDocuments.IsUsable(previous, version)) continue;
                Commit(previous, latest, cacheHistory, version, log);
                log($"StartupStorage migrated {previous} to {latest}");
                return true;
            }
            return false;
        }
        finally
        {
            foreach (var mutex in Enumerable.Reverse(locks))
            {
                mutex.ReleaseMutex();
                mutex.Dispose();
            }
        }
    }

    private static void Commit(string source, string target, IReadOnlyList<string> cacheHistory,
        int version, Action<string> log)
    {
        string parent = Path.GetDirectoryName(target)!;
        if ((Directory.Exists(parent) && !IsPlainDirectory(parent))
            || (Directory.Exists(target) && !IsPlainDirectory(target)))
            throw new IOException("Configuration destination is redirected.");
        Directory.CreateDirectory(parent);
        string staging = StoragePaths.StagingDirectory(target);
        if (Directory.Exists(staging))
        {
            if (!IsPlainDirectory(staging)) throw new IOException("Configuration migration staging is redirected.");
            Directory.Move(staging, staging + ".interrupted-" + Guid.NewGuid().ToString("N"));
        }
        Directory.CreateDirectory(staging);
        foreach (string name in new[] { StorageDocuments.SettingsFile, StorageDocuments.ItemsFile })
        {
            string original = Path.Combine(source, name);
            if (File.Exists(original)) CopyFile(original, Path.Combine(staging, name));
            foreach (string previous in Directory.EnumerateFiles(source, name + ".bak*"))
                CopyFile(previous, Path.Combine(staging, Path.GetFileName(previous)));
        }
        CopyIcons(source, staging);
        File.WriteAllText(Path.Combine(staging, StoragePaths.LegacySystemMarker), source);
        if (!StorageDocuments.IsUsable(staging, version)) throw new IOException("Migrated configuration did not validate.");
        MigrateCache(cacheHistory, source, target, log);
        using (var ready = File.Create(Path.Combine(staging, StoragePaths.ReadyMarker))) ready.Flush(flushToDisk: true);
        Promote(staging, target, log);
    }

    private static void Promote(string staging, string destination, Action<string> log)
    {
        string parent = Path.GetDirectoryName(destination)!;
        if (!IsPlainDirectory(parent) || (Directory.Exists(destination) && !IsPlainDirectory(destination)))
            throw new IOException("Configuration destination is redirected.");
        string backup = Path.Combine(parent, ".egl-storage-previous-" + Guid.NewGuid().ToString("N"));
        if (Directory.Exists(destination)) Directory.Move(destination, backup);
        try { Directory.Move(staging, destination); }
        catch
        {
            if (Directory.Exists(backup) && !Directory.Exists(destination)) Directory.Move(backup, destination);
            throw;
        }
        if (Directory.Exists(backup)) log($"StartupStorage preserved previous destination at {backup}");
    }

    private static void CopyIcons(string source, string staging)
    {
        string icons = Path.Combine(source, "ico");
        if (!IsPlainDirectory(icons)) return;
        string destination = Path.Combine(staging, "ico");
        Directory.CreateDirectory(destination);
        foreach (string file in Directory.EnumerateFiles(icons))
            CopyFile(file, Path.Combine(destination, Path.GetFileName(file)));
    }

    private static void CopyFile(string source, string target)
    {
        if (File.GetAttributes(source).HasFlag(FileAttributes.ReparsePoint)) return;
        using var input = File.OpenRead(source);
        using var output = new FileStream(target, FileMode.CreateNew, FileAccess.Write,
            FileShare.None, 4096, FileOptions.WriteThrough);
        input.CopyTo(output);
        output.Flush(flushToDisk: true);
    }

    private static void MigrateCache(IReadOnlyList<string> history, string source, string target, Action<string> log)
    {
        try
        {
            string latest = history[^1];
            string newestRead = Path.Combine(latest, StoragePaths.AnnouncementsFileName);
            string newestCounts = StoragePaths.LaunchCountsFile(latest, target);
            foreach (string previous in history.Reverse())
            {
                if (!IsPlainDirectory(previous) || !IsPlainDirectory(Path.GetDirectoryName(previous)!)) continue;
                CopyCacheFile(Path.Combine(previous, StoragePaths.AnnouncementsFileName), newestRead);
                CopyCacheFile(StoragePaths.LaunchCountsFile(previous, source), newestCounts);
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            log($"StartupStorage cache migration failed: {ex.Message}");
        }
    }

    private static void CopyCacheFile(string source, string target)
    {
        if (!File.Exists(source) || File.Exists(target) || File.GetAttributes(source).HasFlag(FileAttributes.ReparsePoint)) return;
        string directory = Path.GetDirectoryName(target)!;
        string parent = Path.GetDirectoryName(directory)!;
        if ((Directory.Exists(parent) && !IsPlainDirectory(parent)) || (Directory.Exists(directory) && !IsPlainDirectory(directory))) return;
        Directory.CreateDirectory(directory);
        string temporary = target + ".tmp." + Guid.NewGuid().ToString("N");
        try
        {
            File.Copy(source, temporary);
            File.Move(temporary, target);
        }
        finally { if (File.Exists(temporary)) File.Delete(temporary); }
    }

    private static bool IsPlainDirectory(string path) => Directory.Exists(path)
        && (File.GetAttributes(path) & FileAttributes.ReparsePoint) == 0;
}
