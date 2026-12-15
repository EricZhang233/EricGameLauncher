using System.Diagnostics;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
using EricGameLauncher.Installation;
using updater.cfgver;

namespace EricGameLauncher;

internal sealed record LegacyProgramImportResult(ConfigurationImportResult Configuration, string? CleanupWarning);

internal sealed class LegacyProgramImport
{
    private const string Executable = InstallRegistration.ProductName + ".exe";
    private readonly DateTime directoryCreated;
    private readonly DateTime executableModified;
    private readonly long executableLength;
    public string ProgramDirectory { get; }
    public string DataDirectory { get; }
    public ConfigurationArchive Archive { get; }
    public ConfigurationSections Sections { get; }

    private LegacyProgramImport(string directory, string data, string version)
    {
        ProgramDirectory = directory;
        DataDirectory = data;
        directoryCreated = Directory.GetCreationTimeUtc(directory);
        var executable = new FileInfo(Path.Combine(directory, Executable));
        executableModified = executable.LastWriteTimeUtc;
        executableLength = executable.Length;
        using var lease = ConfigPersistence.Enter(data);
        Archive = ConfigurationArchive.ReadLegacyDirectory(data, version, out var sections);
        Sections = sections;
    }

    internal static LegacyProgramImport Open(string path)
        => Open(path, StoragePaths.GlobalHistory.Reverse().Skip(1), ConfigService.SystemBasePath);

    internal static LegacyProgramImport Open(string path, string legacySystem, string migratedSystem)
        => Open(path, [legacySystem], migratedSystem);

    private static LegacyProgramImport Open(string path, IEnumerable<string> legacyDirectories, string migratedSystem)
    {
        string directory = CanonicalDirectory(path);
        string version = ValidateProgram(directory);
        string data = Path.Combine(directory, "Data");
        bool portable = HasDirectory(data);
        if (!portable)
        {
            data = legacyDirectories.FirstOrDefault(directory => HasDirectory(directory) && StorageDocuments.HasFiles(directory)) ?? "";
            string marker = Path.Combine(migratedSystem, StoragePaths.LegacySystemMarker);
            if (data.Length == 0 && File.Exists(marker)
                && legacyDirectories.Contains(File.ReadAllText(marker), StringComparer.OrdinalIgnoreCase))
                data = migratedSystem;
        }

        if (data.Length == 0 || !HasDirectory(data)) throw new InvalidDataException(Text.T("ConfigArchive_LegacyMissing"));
        data = CanonicalDirectory(data);
        if (!portable && Overlaps(directory, data)) throw InvalidProgram();
        return new LegacyProgramImport(directory, data, version);
    }

    internal LegacyProgramImportResult Import(ConfigurationImportMode mode, ConfigurationImportPlan plan, Action<string>? recycle = null)
    {
        VerifyProgram();
        using (ConfigPersistence.Enter(DataDirectory))
        {
            var current = ConfigurationArchive.ReadLegacyDirectory(DataDirectory, Archive.Information.GeneratorVersion, out var sections);
            if (sections != Sections || !Archive.Matches(current)) throw new ConfigurationChangedException();
        }

        var result = Archive.Import(Sections, mode, plan);
        try
        {
            VerifyProgram();
            (recycle ?? WindowsFolders.Recycle)(ProgramDirectory);
            LogService.Write("Config", $"Old program directory recycled after configuration import: {ProgramDirectory}");
            return new(result, null);
        }
        catch (Exception ex)
        {
            LogService.Write("Config", $"Old program directory could not be recycled: {ProgramDirectory}", ex);
            return new(result, string.Format(Text.T("ConfigArchive_LegacyCleanupWarning"), ProgramDirectory));
        }
    }

    private void VerifyProgram()
    {
        if (!string.Equals(CanonicalDirectory(ProgramDirectory), ProgramDirectory, StringComparison.OrdinalIgnoreCase))
            throw new ConfigurationChangedException();
        ValidateProgram(ProgramDirectory);
        var executable = new FileInfo(Path.Combine(ProgramDirectory, Executable));
        if (Directory.GetCreationTimeUtc(ProgramDirectory) != directoryCreated || executable.LastWriteTimeUtc != executableModified
            || executable.Length != executableLength) throw new ConfigurationChangedException();
    }

    private static string ValidateProgram(string directory)
    {
        string active = CanonicalDirectory(AppPaths.InstallDirectory);
        string activeData = ConfigService.ConfigurationDirectory();
        if (Directory.Exists(activeData)) activeData = CanonicalDirectory(activeData);
        string? registered = InstallRegistration.RegisteredDirectory();
        if (!string.IsNullOrEmpty(registered) && Directory.Exists(registered)) registered = CanonicalDirectory(registered);
        string[] personalFolders =
        [
            Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),
            Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),
            Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments),
            Environment.GetFolderPath(Environment.SpecialFolder.MyPictures),
            Environment.GetFolderPath(Environment.SpecialFolder.MyMusic),
            Environment.GetFolderPath(Environment.SpecialFolder.MyVideos),
            Environment.GetFolderPath(Environment.SpecialFolder.CommonDocuments),
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "Downloads")
        ];
        if (Overlaps(directory, active) || Overlaps(directory, activeData) || StoragePaths.GlobalHistory.Any(location => Overlaps(directory, location))
            || (!string.IsNullOrEmpty(registered) && Overlaps(directory, registered))
            || personalFolders.Any(folder => folder.Length != 0 && string.Equals(directory, Path.TrimEndingDirectorySeparator(folder), StringComparison.OrdinalIgnoreCase))
            || StoragePolicy.IsProtectedDirectory(directory) || File.Exists(Path.Combine(directory, InstallRegistration.UninstallerName))
            || File.Exists(Path.Combine(directory, "._install_manifest")))
            throw InvalidProgram();

        string executable = Path.Combine(directory, Executable);
        if (!File.Exists(executable) || File.GetAttributes(executable).HasFlag(FileAttributes.ReparsePoint)) throw InvalidProgram();
        var version = FileVersionInfo.GetVersionInfo(executable);
        if (!string.Equals(version.ProductName, InstallRegistration.ProductName, StringComparison.OrdinalIgnoreCase)
            && !string.Equals(Path.GetFileNameWithoutExtension(version.OriginalFilename), InstallRegistration.ProductName, StringComparison.OrdinalIgnoreCase))
            throw InvalidProgram();
        foreach (string name in new[] { InstallRegistration.ProductName, InstallRegistration.ProductName + ".Cli" })
        {
            foreach (var process in Process.GetProcessesByName(name))
            {
                using (process)
                {
                    if (process.Id == Environment.ProcessId || process.HasExited) continue;
                    if (string.Equals(Path.GetDirectoryName(process.MainModule?.FileName), directory, StringComparison.OrdinalIgnoreCase))
                        throw new IOException(Text.T("ConfigArchive_LegacyRunning"));
                }
            }
        }
        return version.ProductVersion ?? "";
    }

    private static bool HasDirectory(string path)
    {
        try
        {
            if (!File.GetAttributes(path).HasFlag(FileAttributes.Directory)) throw InvalidProgram();
            return true;
        }
        catch (FileNotFoundException) { return false; }
        catch (DirectoryNotFoundException) { return false; }
    }

    private static bool Overlaps(string left, string right)
    {
        right = Path.TrimEndingDirectorySeparator(Path.GetFullPath(right));
        return left.Equals(right, StringComparison.OrdinalIgnoreCase)
            || left.StartsWith(Path.EndsInDirectorySeparator(right) ? right : right + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)
            || right.StartsWith(Path.EndsInDirectorySeparator(left) ? left : left + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase);
    }

    private static string CanonicalDirectory(string path)
    {
        string full = Path.TrimEndingDirectorySeparator(Path.GetFullPath(path));
        if (!Directory.Exists(full)) throw InvalidProgram();
        for (DirectoryInfo? parent = new DirectoryInfo(full); parent != null; parent = parent.Parent)
            if (parent.Attributes.HasFlag(FileAttributes.ReparsePoint)) throw InvalidProgram();
        const uint readAttributes = 0x80, shareAll = 7, openExisting = 3, openDirectory = 0x02000000;
        using var handle = CreateFileW(full, readAttributes, shareAll, 0, openExisting, openDirectory, 0);
        if (handle.IsInvalid) throw InvalidProgram();
        var resolved = new System.Text.StringBuilder(32768);
        uint length = GetFinalPathNameByHandleW(handle, resolved, (uint)resolved.Capacity, 0);
        if (length == 0 || length >= (uint)resolved.Capacity) throw InvalidProgram();
        string final = resolved.ToString();
        if (final.StartsWith(@"\\?\UNC\", StringComparison.OrdinalIgnoreCase)) return @"\\" + final[8..];
        return final.StartsWith(@"\\?\", StringComparison.Ordinal) ? final[4..] : final;
    }

    private static InvalidDataException InvalidProgram() => new(Text.T("ConfigArchive_LegacyInvalidDirectory"));

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern SafeFileHandle CreateFileW(string path, uint access, uint sharing, nint security, uint disposition, uint flags, nint template);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern uint GetFinalPathNameByHandleW(SafeFileHandle file, System.Text.StringBuilder path, uint count, uint flags);
}
