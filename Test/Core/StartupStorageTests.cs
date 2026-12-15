using updater.cfgver;
using Xunit;

namespace EricGameLauncher.Tests;

public sealed class StartupStorageTests : IDisposable
{
    private readonly DirectoryInfo fixture = Directory.CreateTempSubdirectory("EGL.StorageHistory.");

    private (string Data, string Cache) Location(string name) => (
        Path.Combine(fixture.FullName, name, "data"), Path.Combine(fixture.FullName, name, "cache"));

    private static void Write(string directory, string name, string content)
    {
        Directory.CreateDirectory(directory);
        File.WriteAllText(Path.Combine(directory, name), content);
    }

    [Fact]
    public void EmbeddedHistoryKeepsPreviousLocationsBeforeLatest()
    {
        Assert.EndsWith(Path.Combine("eric", "EricGameLauncher"), StoragePaths.GlobalHistory[0]);
        Assert.EndsWith(Path.Combine("eric", "ericgamelauncher"), StoragePaths.CacheHistory[0]);
        Assert.EndsWith(Path.Combine("EricSoft", "EricGameLauncher"), StoragePaths.GlobalHistory[1]);
        Assert.EndsWith(Path.Combine("EricSoft", "ericgamelauncher"), StoragePaths.CacheHistory[1]);
        var portable = StoragePaths.PortableHistory(fixture.FullName)[0];
        Assert.Equal(Path.Combine(fixture.FullName, "Data"), portable);
    }

    [Fact]
    public void LatestUsableConfigurationSkipsMigrationAndRestart()
    {
        var old = Location("old");
        var latest = Location("latest");
        Write(old.Data, "settings.yaml", "appTitle: Old");
        Write(old.Cache, StoragePaths.AnnouncementsFileName, "notice");
        Write(latest.Data, "items.yaml", "version: 1\nitems: []");

        Assert.False(StartupStorageMigration.Migrate([old.Data, latest.Data], [old.Cache, latest.Cache], 1, _ => { }));
        Assert.False(File.Exists(Path.Combine(latest.Data, "settings.yaml")));
        Assert.False(Directory.Exists(latest.Cache));
        Assert.True(File.Exists(Path.Combine(old.Data, "settings.yaml")));
    }

    [Fact]
    public void ChoosesNewestUsableHistoryAndCopiesAssociatedDataOnce()
    {
        var oldest = Location("oldest");
        var source = Location("compatible");
        var unusable = Location("unusable");
        var latest = Location("latest");
        Write(oldest.Data, "settings.yaml", "appTitle: Oldest");
        Write(source.Data, "settings.yaml", "appTitle: Newest usable\npluginPreference: untouched\n");
        Write(source.Data, "settings.yaml.bak", "historical backup");
        Write(Path.Combine(source.Data, "ico"), "cover.ico", "icon");
        Write(source.Data, "items.yaml", $"""
            version: 1
            items:
            - id: sample
              icon: '{Path.Combine(source.Data, "ico", "cover.ico")}'
              actions:
                main:
                  path: 'C:\fixture.exe'
            """);
        Write(unusable.Cache, StoragePaths.AnnouncementsFileName, "notice from newest cache");
        Write(source.Cache, Path.GetFileName(StoragePaths.LaunchCountsFile(source.Cache, source.Data)), "{}");
        Write(source.Cache, "transient.download", "temporary");
        Write(unusable.Data, "items.yaml", "version: 17\nitems: []");
        Write(latest.Data, "settings.yaml", "appTitle: [not, a, title]");

        string[] dataHistory = [oldest.Data, source.Data, unusable.Data, latest.Data];
        string[] cacheHistory = [source.Cache, unusable.Cache, latest.Cache];
        Assert.True(StartupStorageMigration.Migrate(dataHistory, cacheHistory, 1, _ => { }));
        foreach (string file in new[] { "settings.yaml", "items.yaml", "settings.yaml.bak" })
            Assert.Equal(File.ReadAllBytes(Path.Combine(source.Data, file)), File.ReadAllBytes(Path.Combine(latest.Data, file)));
        Assert.Equal(source.Data, File.ReadAllText(Path.Combine(latest.Data, StoragePaths.LegacySystemMarker)));
        Assert.True(File.Exists(Path.Combine(latest.Data, "ico", "cover.ico")));
        Assert.Equal("notice from newest cache", File.ReadAllText(Path.Combine(latest.Cache, StoragePaths.AnnouncementsFileName)));
        Assert.True(File.Exists(StoragePaths.LaunchCountsFile(latest.Cache, latest.Data)));
        Assert.False(File.Exists(Path.Combine(latest.Cache, "transient.download")));
        Assert.True(File.Exists(Path.Combine(source.Data, "settings.yaml")));
        Assert.Single(Directory.GetDirectories(Path.GetDirectoryName(latest.Data)!, ".egl-storage-previous-*"));
        Assert.False(StartupStorageMigration.Migrate(dataHistory, cacheHistory, 1, _ => { }));
    }

    [Theory]
    [InlineData("config.yaml", "version: 1\nsettings:\n  appTitle: Legacy\nitems: []")]
    [InlineData("config.json", """{"Version":3,"settings":{"appTitle":"Legacy","windowBounds":[1,2,900,600]},"items":[{"Id":"old","MainAction":{"Path":"C:\\game.exe"},"AltAction":{"Path":"alternate","Enabled":true}}],"recycleBinItems":[]}""")]
    public void CombinedConfigurationIsLeftForExplicitImport(string name, string content)
    {
        var legacy = Location("legacy");
        var latest = Location("latest");
        Write(legacy.Data, name, content);
        Assert.False(StartupStorageMigration.Migrate([legacy.Data, latest.Data], [latest.Cache], 1, _ => { }));
        Assert.Equal(content, File.ReadAllText(Path.Combine(legacy.Data, name)));
        Assert.False(Directory.Exists(latest.Data));
    }

    [Fact]
    public void NoUsableHistoryLeavesLatestAndCacheUntouched()
    {
        var old = Location("old");
        var latest = Location("latest");
        Write(old.Data, "items.yaml", "version: 71\nitems: []");
        Write(old.Cache, StoragePaths.AnnouncementsFileName, "notice");
        Write(latest.Data, "settings.yaml", "malformed");
        Assert.False(StartupStorageMigration.Migrate([old.Data, latest.Data], [old.Cache, latest.Cache], 1, _ => { }));
        Assert.Equal("malformed", File.ReadAllText(Path.Combine(latest.Data, "settings.yaml")));
        Assert.False(Directory.Exists(latest.Cache));
    }

    [Fact]
    public void ResumesPreparedPromotionWhenPreviousDestinationIsAlreadyMoved()
    {
        var old = Location("old");
        var latest = Location("latest");
        string staging = StoragePaths.StagingDirectory(latest.Data);
        Write(staging, "settings.yaml", "appTitle: Prepared");
        Write(staging, StoragePaths.ReadyMarker, "");

        Assert.True(StartupStorageMigration.Migrate([old.Data, latest.Data], [latest.Cache], 1, _ => { }));
        Assert.Contains("Prepared", File.ReadAllText(Path.Combine(latest.Data, "settings.yaml")));
        Assert.False(StoragePaths.HasPendingPromotion(latest.Data));
        Assert.False(StartupStorageMigration.Migrate([old.Data, latest.Data], [latest.Cache], 1, _ => { }));
    }

    [Fact]
    public void PortableHistoryUsesTheProgramFolderAndSharedCache()
    {
        string program = Path.Combine(fixture.FullName, "program");
        string cache = Path.Combine(fixture.FullName, "cache");
        string old = Path.Combine(program, "OldData");
        string latest = Path.Combine(program, "Data");
        Write(old, "settings.yaml", "appTitle: Portable");
        Write(cache, Path.GetFileName(StoragePaths.LaunchCountsFile(cache, old)), "{\"item\": 2}");

        Assert.True(StartupStorageMigration.Migrate([old, latest], [cache], 1, _ => { }));
        Assert.Equal("appTitle: Portable", File.ReadAllText(Path.Combine(latest, "settings.yaml")));
        Assert.Equal("{\"item\": 2}", File.ReadAllText(StoragePaths.LaunchCountsFile(cache, latest)));
        Assert.True(File.Exists(Path.Combine(old, "settings.yaml")));
    }

    public void Dispose() => fixture.Delete(recursive: true);
}
