# 游戏平台适配规范

[索引](README.md) · [接口参考](platform-api.md) · [能力声明](platform-capabilities.md) · [其他示例](platform-examples.md) · [验收清单](platform-testing.md)

新增平台只需在 [Core/Platforms](../Core/Platforms/) 添加一个 `<Name>Platform.cs` 文件。把程序集注册声明、适配器、平台专用模型和解析逻辑放在同一文件中。EGL 编译时包含该文件，启动后只读取自身程序集的注册声明。平台顺序按注册序号排列，同序号按类型名排序。

支持 Scan 的插件会自动加入 GUI 平台列表和扫描范围。CLI 参数、`scan --help` 和 `skill` 的平台选项自动生成。无需编辑公共注册表、工程文件、界面或 CLI。已有平台的 partial 方法用于兼容旧调用，新平台无需复制。

## 单文件示例

以下示例假设平台在当前用户目录保存完整的游戏 ID 和标题字典。只有平台能保证清单完整时才适用。

```csharp
using System.Text.Json;

[assembly: EricGameLauncher.RegisterPlatformAttribute<EricGameLauncher.ExamplePlatform>(100)]

namespace EricGameLauncher;

internal sealed class ExamplePlatform() : ManifestPlatform("Example", "example", "example://", "example://home")
{
    public override PlatformCapabilities Capabilities => base.Capabilities | PlatformCapabilities.Manager;

    public override bool IsManager(string path, string arguments) =>
        string.Equals(Path.GetFileName(path), "Example.exe", StringComparison.OrdinalIgnoreCase)
        && string.IsNullOrEmpty(arguments);

    private static string Root => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Example");

    public override PlatformAvailability Probe() =>
        File.Exists(Path.Combine(Root, "installed.json")) ? PlatformAvailability.Available : PlatformAvailability.Missing;

    public override IEnumerable<string> DiscoverLibraries() => [Root];

    public override List<ScannedGame> ReadLibrary(string directory, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        string file = Path.Combine(directory, "installed.json");
        var entries = JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(file))
            ?? throw new InvalidDataException(file);
        if (entries.Keys.Any(string.IsNullOrWhiteSpace)) throw new InvalidDataException(file);
        return entries.Select(entry => new ScannedGame
        {
            Title = entry.Value,
            ExePath = "example://run/" + Uri.EscapeDataString(entry.Key)
        }).ToList();
    }

    public override string? Identity(string path) =>
        path.StartsWith("example://run/", StringComparison.OrdinalIgnoreCase) ? Name + ":" + path["example://run/".Length..] : null;
}
```

注册类需要无参构造函数。构造时只声明元数据，不访问磁盘、注册表或网络。平台名和参数均需唯一。重复注册或占用公共参数时跳过冲突插件并记录日志。

## 选择基类

- 平台能提供完整安装清单，且游戏具有稳定标识时，继承 ManifestPlatform。参考 [Steam](../Core/Platforms/SteamPlatform.cs) 和 [Epic](../Core/Platforms/EpicPlatform.cs)。实现 Probe、DiscoverLibraries、ReadLibrary 和 Identity。扫描与删除前复核读取同一份权威数据。
- 平台只提供启动路径，或必须通过系统接口确认安装状态时，继承 PlatformPlugin。参考 [WeGame](../Core/Platforms/WeGamePlatform.cs)、[Google Play Games](../Core/Platforms/GooglePlayPlatform.cs) 和 [Xbox](../Core/Platforms/XboxPlatform.cs)。实现 ScanAsync。默认返回未验证。需要平台专属校验时实现 Validate 和必要的 ReadForDeletionAsync。

## 接口约定

| 接入点 | 要求 |
| --- | --- |
| Name、Option | Name 是游戏库中持久化的平台名，发布后保持稳定。Option 使用唯一的小写 CLI 参数名，不含前导短横线，避开通用参数。 |
| Detect、DetectAsync | 普通协议优先通过构造参数声明。同步检测保持轻量。需要查询系统才能确认身份时用异步检测。未命中返回 null。 |
| 默认管理器、ConfirmedManager | 仅提供已确认的启动目标。用户自定义管理器始终优先。 |
| ScanAsync、ReadLibrary | ScanAsync 返回 PlatformRead。未安装时返回 PlatformError.NotInstalled，其他故障参照[标准错误与文案](platform-messages.md)。ReadLibrary 读取单个库，库不可读时抛出异常。成功但没有游戏返回空列表。清单损坏、权限不足、库不完整时抛出异常。取消请求应向上传递。 |
| ScannedGame | 填写 Title、ExePath，按需填写 ManagerPath。底层校验字段并按 Name 填充 PlatformBadge。 |
| IsManager | 识别客户端程序或系统应用标识，区分带游戏启动参数的命令。 |
| LaunchTarget | 默认直接使用保存的路径。需要转换时只返回启动命令，由公共服务负责执行和计数。用户指定的备用命令优先。 |
| IsLocalTargetInstalled | 仅在能判断特殊本地目标是否安装时返回布尔值。不属于该平台或无法确认时返回 null。 |
| Identity、MatchesAlternative | 稳定标识包含平台前缀，未命中返回 null。不要按标题去重。多个启动路径对应同一游戏时实现 MatchesAlternative。MatchesExisting 同时影响分类和导入。 |
| HandlesExecutable、ResolveExecutable | 仅接管能识别的路径，区分属性页快捷方式和配置图标解析。接管后找不到可执行文件可返回 null。 |
| Validate、ReadForDeletionAsync | 缺失、异常及未请求的平台不能判失效。删除前重读所需数据，无法确认时返回 Unknown，复核失败时返回标准错误或抛出异常。禁止以部分清单推断卸载。 |
| Capabilities | 声明支持的扫描、管理器、图标来源、库发现、验证、可用性、身份或启动转换能力。通过 platforms 查看。 |
| Probe、DiscoverLibraries | 返回本机扫描数据源的可用性和库位置。不要把无法确认视为明确缺失。 |
| Initialize、Shutdown、ClearCache | 第一次使用时初始化，设置变动和退出时释放资源。初始化应保持轻量。 |
| Fields、AcceptOption、SettingsVersion、Migrate | [配置开发](platform-configuration.md)说明类型、标签、默认值、额外校验与逐版本迁移。 |

平台专属文件解析、注册表访问和协议细节留在适配器或对应的 Helper 内。调度器统一记录平台异常。补充日志时避免输出密钥和原始清单。

## 接入检查

1. 检查已有库中的平台名、管理器优先级、启动路径及图标解析。普通文件和其他平台地址不能被误识别。
2. 在 Test/Regression 补充正常清单、空库、平台缺失、异常隔离、重复导入、失效判定和删除前复核的适用场景。确认失败平台进入未验证组，其他平台仍可扫描。
3. 核对全量扫描、单平台参数、分类和 JSON 输出。检查帮助和内嵌指南是否自动列出新参数。通用文案由底层统一提供。
4. 按仓库规定的时机运行测试。
