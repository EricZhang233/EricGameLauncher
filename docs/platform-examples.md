# 单文件接入示例

[索引](README.md) · [完整清单型插件](platform-development.md) · [配置示例](platform-configuration.md)

以下两个示例相互独立。每个代码块对应一个独立的 .cs 文件。名称、协议和目录均为演示值。把代码放入 Core/Platforms，按实际平台替换数据来源。示例只展示接入方式，不随程序注册。

## 仅识别客户端

适用于只需要识别平台程序、启动平台主页的场景。无需空扫描器。给出的参数名用于管理配置，不会添加扫描参数。

```csharp
[assembly: EricGameLauncher.RegisterPlatformAttribute<EricGameLauncher.SampleClientPlatform>(110)]

namespace EricGameLauncher;

internal sealed class SampleClientPlatform() :
    PlatformPlugin("Sample Client", "sampleclient", "sampleclient://", "sampleclient://home")
{
    public override PlatformCapabilities Capabilities => PlatformCapabilities.Manager;

    public override bool IsManager(string path, string arguments) =>
        string.Equals(Path.GetFileName(path), "SampleClient.exe", StringComparison.OrdinalIgnoreCase)
        && string.IsNullOrWhiteSpace(arguments);
}
```

## 多目录扫描，无法证明卸载

用户指定多个目录。每个直接子目录用一个 game.exe 表示一款游戏。只有发现可执行文件才能确认有效；缺少文件可能是磁盘暂时离线，因此不主动判定失效。

```csharp
[assembly: EricGameLauncher.RegisterPlatformAttribute<EricGameLauncher.SampleFoldersPlatform>(120)]

namespace EricGameLauncher;

internal sealed class SampleFoldersPlatform() : PlatformPlugin("Sample Folders", "samplefolders")
{
    public override PlatformCapabilities Capabilities => PlatformCapabilities.Scan |
        PlatformCapabilities.Libraries | PlatformCapabilities.Installation | PlatformCapabilities.Validation;

    public override IReadOnlyList<PlatformField> Fields => [PlatformField.Roots];

    public override IEnumerable<string> DiscoverLibraries() => Context.GetFolders(PlatformField.Roots);

    public override PlatformAvailability Probe() => DiscoverLibraries().Any()
        ? PlatformAvailability.Available : PlatformAvailability.Missing;

    public override Task<PlatformRead> ScanAsync(CancellationToken token)
    {
        var games = new List<ScannedGame>();
        foreach (var root in DiscoverLibraries())
        {
            token.ThrowIfCancellationRequested();
            foreach (var directory in Directory.EnumerateDirectories(root))
            {
                token.ThrowIfCancellationRequested();
                string path = Path.Combine(directory, "game.exe");
                if (File.Exists(path))
                    games.Add(new ScannedGame { Title = Path.GetFileName(directory), ExePath = path });
            }
        }
        return Task.FromResult<PlatformRead>(games);
    }

    public override GameValidity Validate(string path, IReadOnlyList<ScannedGame> games, bool includeLocal) =>
        File.Exists(path) ? GameValidity.Valid : GameValidity.Unknown;
}
```

对于系统程序包，参考 [Xbox](../Core/Platforms/XboxPlatform.cs) 的异步识别与安装核验。对于历史启动地址，参考 [WeGame](../Core/Platforms/WeGamePlatform.cs) 的附加路径匹配。
