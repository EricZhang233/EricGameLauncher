# 游戏平台适配文档（GamePlatform）

- [游戏平台适配规范](#development)
- [平台架构](#architecture)
- [平台能力声明](#capabilities)
- [平台接口参考](#api)
- [生命周期、并发和取消](#lifecycle)
- [平台标准错误与文案](#messages)
- [平台配置开发](#configuration)
- [平台配置与诊断](#settings)
- [单文件接入示例](#examples)
- [平台接入验收](#testing)


<a id="development"></a>

## 游戏平台适配规范

新增平台只需在 [Core/Platforms](../Core/Platforms/) 添加一个 `<Name>Platform.cs` 文件。把程序集注册声明、适配器、平台专用模型和解析逻辑放在同一文件中。EGL 编译时包含该文件，启动后只读取自身程序集的注册声明。平台顺序按注册序号排列，同序号按类型名排序。

支持 Scan 的插件会自动加入 GUI 平台列表和扫描范围。CLI 参数、`scan --help` 和 `skill` 的平台选项自动生成。无需编辑公共注册表、工程文件、界面或 CLI。已有平台的 partial 方法用于兼容旧调用，新平台无需复制。

### 单文件示例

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

### 选择基类

- 平台能提供完整安装清单，且游戏具有稳定标识时，继承 ManifestPlatform。参考 [Steam](../Core/Platforms/SteamPlatform.cs) 和 [Epic](../Core/Platforms/EpicPlatform.cs)。实现 Probe、DiscoverLibraries、ReadLibrary 和 Identity。扫描与删除前复核读取同一份权威数据。
- 平台只提供启动路径，或必须通过系统接口确认安装状态时，继承 PlatformPlugin。参考 [WeGame](../Core/Platforms/WeGamePlatform.cs)、[Google Play Games](../Core/Platforms/GooglePlayPlatform.cs) 和 [Xbox](../Core/Platforms/XboxPlatform.cs)。实现 ScanAsync。默认返回未验证。需要平台专属校验时实现 Validate 和必要的 ReadForDeletionAsync。

### 接口约定

| 接入点 | 要求 |
| --- | --- |
| Name、Option | Name 是游戏库中持久化的平台名，发布后保持稳定。Option 使用唯一的小写 CLI 参数名，不含前导短横线，避开通用参数。 |
| Detect、DetectAsync | 普通协议优先通过构造参数声明。同步检测保持轻量。需要查询系统才能确认身份时用异步检测。未命中返回 null。 |
| 默认管理器、ConfirmedManager | 仅提供已确认的启动目标。用户自定义管理器始终优先。 |
| ScanAsync、ReadLibrary | ScanAsync 返回 PlatformRead。未安装时返回 PlatformError.NotInstalled，其他故障参照[标准错误与文案](#messages)。ReadLibrary 读取单个库，库不可读时抛出异常。成功但没有游戏返回空列表。清单损坏、权限不足、库不完整时抛出异常。取消请求应向上传递。 |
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
| Fields、AcceptOption、SettingsVersion、Migrate | [配置开发](#configuration)说明类型、标签、默认值、额外校验与逐版本迁移。 |

平台专属文件解析、注册表访问和协议细节留在适配器或对应的 Helper 内。调度器统一记录平台异常。补充日志时避免输出密钥和原始清单。

### 接入检查

1. 检查已有库中的平台名、管理器优先级、启动路径及图标解析。普通文件和其他平台地址不能被误识别。
2. 在 Test/Regression 补充正常清单、空库、平台缺失、异常隔离、重复导入、失效判定和删除前复核的适用场景。确认失败平台进入未验证组，其他平台仍可扫描。
3. 核对全量扫描、单平台参数、分类和 JSON 输出。检查帮助和内嵌指南是否自动列出新参数。通用文案由底层统一提供。
4. 按仓库规定的时机运行测试。

<a id="architecture"></a>

## 平台架构

### 代码位置

| 职责 | 入口 |
| --- | --- |
| 注册、排序、名称和参数冲突校验 | [PlatformRegistry.cs](../Core/PlatformRegistry.cs) |
| 能力、状态、配置和扫描结果模型 | [PlatformModels.cs](../Core/PlatformModels.cs) |
| 平台接口和多库清单基类 | [PlatformPlugin.cs](../Core/PlatformPlugin.cs) |
| 能力契约、选项类型、版本迁移 | [PlatformOptions.cs](../Core/PlatformOptions.cs) |
| 初始化、并发控制、超时和资源释放 | [PlatformContext.cs](../Core/PlatformContext.cs) |
| 调用保护、匹配、探测和设置 | [PlatformService.cs](../Core/PlatformService.cs) |
| 扫描调度和游戏身份 | [PlatformScan.cs](../Core/PlatformScan.cs) |
| 分类、验证和删除复核 | [ScanService.cs](../Core/ScanService.cs) |
| 各平台的注册声明、解析和辅助函数 | [Core/Platforms](../Core/Platforms/) |

### 一次扫描

1. 程序从自身程序集读取注册声明，按序号和类型名排序。构造失败、重名或参数冲突的适配器会被跳过并记录日志。
2. 全量扫描请求全部声明 Scan 的已注册平台，并检查本地项目。指定平台时只核验请求范围内的条目。禁用或缺失的平台不读取游戏清单。
3. 每个平台独立探测和读取。完整的空清单表示扫描成功，平台缺失时返回 NotInstalled，数据损坏或库不完整时返回[标准错误](#messages)或抛出异常。多库清单必须全部读取成功才能提交结果。
4. 底层检查名称和启动路径，填写平台名，按游戏身份合并重复结果。分类和导入共享身份与附加匹配规则。
5. 项目状态分为有效、失效、未验证。未请求的平台不进入本次分类。缺失、禁用、超时或扫描失败的平台只能产生未验证项目。清理前重新读取相关库并核对条目身份与有效性。

### 生命周期与边界

适配器构造时只声明元数据，首次使用时初始化。设置变更、存储模式切换和进程退出会触发资源释放。已有调用尚未结束时延迟释放。再次使用时按需初始化。

同一插件的扫描、异步识别和探测串行执行。等待超时或取消时，调用方停止等待，迟到的结果不会覆盖扫描状态。进程内的同步系统调用可能继续执行，插件应在遍历和异步调用之间响应取消。同步身份、匹配和启动解析必须保持轻量。

插件随程序编译并共享进程权限。运行时不加载外部 DLL。

<a id="capabilities"></a>

## 平台能力声明

注册时读取一次 Capabilities。底层对比方法覆盖与标志，检查通过后缓存元数据。同一类从父类继承的覆盖实现也计入。冲突项写入 Platform 日志，其他平台继续注册。

| 标志 | 实现要求 | 生效位置 |
| --- | --- | --- |
| None | 无可选能力。仍可提供协议识别。 | 平台管理、识别 |
| Scan | 覆盖 ScanAsync 或继承清单基类 | GUI 扫描范围、CLI 选项、帮助、扫描调度 |
| Installation | Probe | 诊断与扫描前检查 |
| Libraries | DiscoverLibraries | 库目录诊断、清单基类遍历 |
| Manager | 默认 manager、IsManager 或 ConfirmedManager 至少一项 | 客户端识别、管理器解析 |
| Executable | 同时实现 HandlesExecutable 和 ResolveExecutable | 图标来源 |
| Identity | Identity | 等价启动地址识别、分类和去重 |
| Validation | Validate，且必须声明 Scan | 失效判定、删除前复核 |
| CustomLaunch | LaunchTarget | 主启动命令转换 |

### 组合规则

- PlatformPlugin 默认声明 Scan。一个只识别客户端的插件应显式返回 Manager，并实现 IsManager。
- ManifestPlatform 已提供 Scan、Validation、Libraries、Identity、Installation 五个标志。派生类需提供 Probe、DiscoverLibraries、ReadLibrary 和 Identity。添加管理器或图标解析时使用 `base.Capabilities | ...`。
- 覆盖 ReadForDeletionAsync 或 IsLocalTargetInstalled 需要 Validation。只支持发现、无法证明卸载的平台应保留 Unknown。
- Detect、DetectAsync、附加路径匹配和配置不要求额外标志。扫描参数只针对支持 Scan 的适配器生成。
- 未知标志、只实现半对可执行文件接口、实现与标志不一致均拒绝注册。平台名和参数不区分大小写。保留 User、公共扫描参数、帮助参数以及需要值的 CLI 参数。

### 排查顺序

先用 `platforms --list --json` 检查注册结果和能力，再用 `platforms --probe --json` 检查数据源。平台未出现时查看注册日志。已注册但没有扫描参数时检查 Scan 和 ScanAsync。

<a id="api"></a>

## 平台接口参考

接口属于 EGL 内部源码。实现类放入 [Core/Platforms](../Core/Platforms/)，与主程序共同编译。下表对应 [PlatformPlugin](../Core/PlatformPlugin.cs) 和 [数据模型](../Core/PlatformModels.cs)。

### 声明和元数据

| 接口 | 输入、输出和约束 |
| --- | --- |
| RegisterPlatformAttribute<T>(order = 100) | 程序集声明。T 必须是有公共无参构造函数的具体适配器。序号越小越先匹配。 |
| PlatformPlugin(name, option, protocol = "", manager = null) | Name 是持久化平台名，Option 是配置和 CLI 标识。协议前缀按大小写不敏感匹配。manager 是已验证的默认启动地址。 |
| Capabilities | 返回 PlatformCapabilities 组合。注册时读取并检查，运行时使用 Contract.Flags 快照。 |
| Fields、SettingsVersion | 返回 PlatformField 列表和初始为 1 的整数版本。声明在注册时冻结，必须与用户配置无关。 |
| AcceptOption(field, value) | 输入固定 PlatformField 和已标准化的值。返回 false 拒绝该值；抛出异常也会阻止写入。 |
| Migrate(fromVersion, values) | 在字典副本中执行一次从 N 到 N+1 的变换。不得改写配置文件。 |
| Context | 读取当前平台设置。提供 Get、GetBoolean、GetInteger、GetNumber、GetFolders。未知键会抛出异常。 |
| Initialize、Shutdown、ClearCache | 均无参数。首次业务调用前初始化，停止时默认调用 ClearCache。详见[生命周期](#lifecycle)。 |

### 识别、启动和图标

| 方法 | 约定 |
| --- | --- |
| Detect(path) | 返回 GamePlatformInfo 或 null。结果包含 PlatformName、UrlProtocol 和可选 DefaultLauncherPath。同步入口只做快速判别。 |
| DetectAsync(path, token) | 返回 Task<GamePlatformInfo?>。默认委托 Detect，系统查询需要传递取消信号。 |
| IsManager(path, arguments) | 识别客户端本身，避免把启动某个游戏的命令判为客户端。 |
| ConfirmedManager(path) | 仅在项目已经标明平台时调用。返回管理器地址或 null。用户自定义管理器优先。 |
| LaunchTarget(path) | 返回主启动命令。不得在此直接启动进程或计数。显式备用命令优先。 |
| HandlesExecutable(path, shortcut) | 判断插件是否接管图标来源。shortcut 表示属性面板选取快捷方式的场景。 |
| ResolveExecutable(path) | 返回可执行文件路径，无法解析时返回 null。 |
| Identity(path) | 返回含平台命名空间的稳定身份，未命中返回 null。不要对陌生协议生成身份。 |
| MatchesExisting(game, command, key) | 通用身份未匹配时检查库中的历史启动命令。key 是扫描游戏的规范身份。 |
| MatchesAlternative(game, command) | 默认由 MatchesExisting 调用。适合匹配同一安装目录中的另一启动程序。 |

### 扫描和验证

| 方法 | 约定 |
| --- | --- |
| Probe() | 返回 PlatformAvailability。Available 表示可访问数据源，Missing 表示缺失，Unknown 允许继续尝试。Failed 进入失败记录，Disabled 跳过。 |
| DiscoverLibraries() | 返回 IEnumerable<string>。探测列表按大小写不敏感去重。清单基类将对每个目录调用 ReadLibrary。 |
| ScanAsync(token) | 返回 `Task<PlatformRead>`。返回完整列表或 [PlatformError](#messages)，空列表表示成功且没有游戏。 |
| ManifestPlatform.ReadLibrary(directory, token) | 必须返回一个库的完整列表。目录不可读或解析不全时抛出异常。没有发现任何库时基类返回 NotInstalled。 |
| PrepareGames(games) | 底层校验非空 Title、ExePath，覆盖 PlatformBadge。ManagerPath 可选，ItemId 由底层关联已有条目时填写。 |
| Validate(path, games, includeLocal) | 返回 Valid、Invalid 或 Unknown。games 可能含其他平台，须按 PlatformBadge 筛选。includeLocal 表示本次是否包含本地项目。 |
| IsLocalTargetInstalled(path) | 返回 bool?。仅在能确认特殊本地目标时返回 true 或 false，未命中返回 null。 |
| ReadForDeletionAsync(token) | 默认重新扫描。返回标准错误或抛出异常会跳过该平台。可直接查询系统的适配器可改由 Validate 实时核验。 |

### 失败边界

注册失败只跳过当前声明。业务调用通过 [PlatformService](../Core/PlatformService.cs) 处理，识别不匹配返回 null，验证异常返回 Unknown，启动转换异常返回空命令并阻止该次启动。取消令牌触发时保留 OperationCanceledException。不要把权限不足、超时或清单损坏转换成空列表。

<a id="lifecycle"></a>

## 生命周期、并发和取消

### 从注册到释放

1. EGL 读取自身程序集的注册声明，按序号及类型名排序。构造适配器，验证元数据、能力和默认值。此时不能访问 Context 中尚未装载的设置。
2. 首次读取设置时，底层复制配置，执行逐版迁移和校验。失败的平台处于禁用状态，原设置保持不变。
3. 首次受管业务调用执行 Initialize。重复调用复用该实例。初始化失败时当前调用失败，后续允许再次尝试。初始化必须快速且可重复。
4. 配置保存、外部配置重载发生变化、存储切换和进程退出会触发 Stop。没有活动调用时执行 Shutdown。有活动调用时标记待停止，最后一个调用离开后释放。Shutdown 默认清理缓存。
5. 再次启用后下一次调用按需重新初始化。插件不能依赖退出时一定有机会写盘。

### 调用边界

| 调用 | 并发和超时 |
| --- | --- |
| 扫描、删除复核、异步识别、主动探测 | 同一平台共享一个异步执行槽。等待执行槽也计入超时。默认 120 秒，可按平台更改。 |
| 同步识别、身份、管理器、图标、启动和校验 | 同步调用有异常保护，不受异步计时器强制中断。可以和异步工作重叠，避免共享可变状态。 |
| 注册、配置声明、迁移和校验 | 只处理内存数据。不要在构造、元数据读取或设置访问器中递归读取 Context。 |

调用方取消时停止等待并传递取消信号。单个平台超过时限会报告 TimeoutException，其他平台可以继续。迟到的结果不合入本次扫描。任务尚未结束时底层阻止同一插件叠加运行，完成后才允许复用。

.NET 不能安全地强制中断任意进程内同步调用。目录遍历应在每个库、每批文件之间执行 `token.ThrowIfCancellationRequested()`。异步数据源应把令牌传到底层。不要把无限等待放入同步接口。插件和主程序共享进程，异常保护不能替代进程隔离。

<a id="messages"></a>

## 平台标准错误与文案

平台选择错误码和配置字段。公共层管理 [固定目录](../Core/PlatformMessages.cs)，[text.yaml](../text.yaml) 提供中英文文案。插件不声明显示文本、翻译、资源键、选项标签、枚举显示值或格式化参数。品牌名称在注册时声明一次。游戏名称、安装路径和协议属于业务数据。

### 平台名占位符

公共模板中唯一的平台专属占位符是 `<ptn>`。渲染时使用当前适配器的注册名称 Name 进行字面替换。调用方不能传入其他名称，也不能传任意替换字典。用户修改游戏标题、CLI 参数大小写和扫描清单中的平台字段均不会改变这里的名称。

以 `PlatformError.AccessDenied` 为例，Steam 和 Xbox 共用 `没有权限读取 <ptn> 游戏库。` 这条模板。配置项也适用同一规则，例如 `PlatformField.Roots` 的中文标签为 `<ptn> 游戏库目录`。

### 扫描和复核

```csharp
public override Task<PlatformRead> ScanAsync(CancellationToken token)
{
    token.ThrowIfCancellationRequested();
    if (!IsInstalled()) return Task.FromResult<PlatformRead>(PlatformError.NotInstalled);
    if (!CanReadVersion()) return Task.FromResult<PlatformRead>(PlatformError.UnsupportedVersion);
    return Task.FromResult<PlatformRead>(ReadGames(token));
}
```

示例中的 IsInstalled、CanReadVersion 和 ReadGames 由适配器实现。异步方法中可直接写 `return PlatformError.AccessDenied;` 或返回完整的游戏列表。空列表表示读取成功。同步清单解析方法可以抛出 `new PlatformException(PlatformError.ManifestCorrupted, ex)` 保留原始原因。调用方取消时继续传播取消异常。

| 标准错误 | 适用情况 |
| --- | --- |
| NotInstalled | 平台未安装。扫描正常跳过，列入 Unavailable，不作为故障提示。 |
| LibraryNotFound | 已确认安装，但本应存在的库、磁盘或文件缺失。 |
| AccessDenied | 权限不足。 |
| ManifestCorrupted | 清单内容损坏、不完整或无法解析。 |
| UnsupportedVersion | 插件确认版本不兼容。 |
| Timeout | 操作超过平台时限。 |
| LibraryUnavailable | 其他无法读取数据源的情况。 |
| ConfigurationUnavailable | 无法读取或迁移专属设置，暂时停用。 |
| InvalidConfiguration | 提交的选项未通过校验。 |
| Unknown | 无法归类的异常或未定义错误码。 |

底层会将常见文件、权限、格式和超时异常映射为上述错误。异常原文与内部路径仅用于诊断日志。扫描失败不会使该平台的已有项目进入失效组。自动化读取 `scanStatus.FailureCodes` 和平台探测的 `ErrorCode`。面向用户展示 `Failures` 和 `Error`，避免依赖某种语言的提示内容。

### 扩展公共目录

先复用现有 PlatformError 或 PlatformField。确实需要增加通用语义时，集中修改 Core 目录并在 text.yaml 同时补齐两种语言，更新配置和错误契约用例。新适配器选择已有字段时只需改自己的文件。没有专属设置的适配器无需实现 Fields。

<a id="configuration"></a>

## 平台配置开发

插件只在 Fields 中选择 [PlatformField](../Core/PlatformMessages.cs) 成员。配置键、类型、默认值、可选值和范围由 Core 的固定目录提供。配置标签、下拉项及提示来自 [text.yaml](../text.yaml)。GUI 和 CLI 使用相同的配置声明。enabled、timeout 由公共层提供。CLI 通过 `platforms --list --json` 返回 Schema、Options 和 Version。

| PlatformOptionType | 控件 | 存储和校验 |
| --- | --- | --- |
| Boolean | 复选框 | true 或 false |
| Integer | 数值框 | 32 位整数，支持闭区间上下限 |
| Number | 数值框 | 有限双精度数，使用小数点，拒绝 NaN 和无穷大 |
| Text | 文本框 | 字符串，禁止空字符 |
| Choice | 下拉框 | 保存稳定的 Value，按大小写精确匹配 |
| File | 文本框及文件选择器 | 空值或绝对文件路径 |
| Folder | 文本框及目录选择器 | 空值或绝对目录路径 |
| Folders | 可重复追加的目录选择器 | 分号分隔的绝对路径，去除重复路径并保持顺序。路径本身不能包含分号。 |

目录和文件校验不要求当前在线。读取时仍要检查存在性及权限。仅保存非敏感选项。不要将口令、令牌或密钥放入 Fields，CLI 会显示配置值。

### 声明示例

仅选择平台确实需要的字段。没有专属设置时省略 Fields。当前五个内置平台都不需要专属设置。

| PlatformField | 配置键 | 默认值及约束 |
| --- | --- | --- |
| IncludeAddons | include | false |
| Depth | depth | 2，整数 1 到 10 |
| Scale | scale | 1，数值 0 到 2 |
| Profile | profile | 空文本 |
| Mode | mode | auto，可选 auto、local |
| Manifest | manifest | 空文件路径 |
| Client | client | 空目录路径 |
| Roots | roots | 空目录列表 |

```csharp
public override IReadOnlyList<PlatformField> Fields => [PlatformField.Roots, PlatformField.Profile];

public override bool AcceptOption(PlatformField field, string value) =>
    field != PlatformField.Profile || value.Length <= 64;
```

通过 `Context.GetFolders(PlatformField.Roots)` 等方法读取配置。初始化时可以读取配置，Fields、Migrate 和 AcceptOption 不能递归读取 Context。若缺少某个通用字段，先完善 Core 目录与公共文本资源，再由插件选择该字段。详见[标准错误与文案](#messages)。

### 版本迁移

原有无版本字段的配置按版本 1 读取。新增带默认值的字段可直接补齐。重命名或移除字段时提高 SettingsVersion，并实现每个中间版本的转换。迁移允许输入为空，应保证缺少旧键时也能完成。

```csharp
public override int SettingsVersion => 2;

public override void Migrate(int fromVersion, Dictionary<string, string> values)
{
    if (fromVersion != 1) throw new InvalidDataException();
    values.Remove(PlatformFields.RetiredShortcutsKey);
}
```

读取在副本上迁移。缺失的选项填入默认值，多余的键视为不兼容。高于当前支持版本的配置、字段校验失败或迁移异常都会停用该平台并保留原始数据。成功迁移的结果在修改并保存该平台设置时写回。重置会用当前版本默认值替换该平台配置，其他平台不变。GUI 的重置在点击保存后生效，CLI 的重置立即保存。

<a id="settings"></a>

## 平台配置与诊断

在「扫描本地游戏」窗口点击右上角的齿轮打开「游戏平台」。保存后按新配置重新扫描，取消则保留原有结果和勾选项。「检测平台」按已保存的配置查询扫描数据源状态和库目录。

| 选项 | 默认值 | 行为 |
| --- | --- | --- |
| enabled | true | 关闭后跳过该适配器的扫描和识别。已有条目保留，可继续使用保存的启动路径。 |
| timeout | 120 | 每个平台独立计时，支持 1 到 3600 秒的整数。 |

配置由 EGL 保存在当前存储模式的 settings.yaml 中。平台的 CLI 选项名作为配置键。专属选项仅用于非敏感配置。

「恢复默认」会重置当前平台的启用开关、超时和全部专属设置。点击保存后生效。若配置版本过高或迁移失败，该平台会停止工作并保留原配置。建议先备份配置，确认无需保留旧值后再重置。

### CLI

```powershell
EricGameLauncher.Cli.exe platforms --list --json
EricGameLauncher.Cli.exe platforms --probe --json
EricGameLauncher.Cli.exe platforms --set steam.timeout=180
EricGameLauncher.Cli.exe platforms --set wegame.enabled=false
EricGameLauncher.Cli.exe scan --classify --json
```

使用 `platforms --list --json` 查看 Schema 中的选项类型、默认值、范围和枚举值。使用小数点表示小数，多个目录以分号分隔并将整个赋值参数放在引号中。使用 `platforms --reset google` 立即恢复 Google Play Games 的默认设置。详细约定见[配置开发](#configuration)。

平台检测只检查数据源和库位置。完整扫描还会解析游戏条目。检测可用而扫描失败时，请检查清单内容、目录权限、离线磁盘和超时设置。Xbox 检测使用 Windows 程序包服务。扫描结果中的 scanStatus 给出已完成、不可用及失败的平台，FailureCodes 提供[稳定错误码](#messages)，Failures 提供当前语言的提示，unverifiedGames 列出不能确认的已有项目。

<a id="examples"></a>

## 单文件接入示例

以下两个示例相互独立。每个代码块对应一个独立的 .cs 文件。名称、协议和目录均为演示值。把代码放入 Core/Platforms，按实际平台替换数据来源。示例只展示接入方式，不随程序注册。

### 仅识别客户端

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

### 多目录扫描，无法证明卸载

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

<a id="testing"></a>

## 平台接入验收

仓库的测试入口为根目录的 `dotnet test`。仅在准备发布或用户明确要求时执行。普通 Debug 编译只说明项目可构建。下表是验收清单，不能用作已通过的测试记录。

| 场景 | 预期 |
| --- | --- |
| 单文件接入 | 只新增一个平台文件即可注册。扫描插件出现在 GUI、扫描参数、帮助和内嵌指南中。无扫描能力的插件只出现在平台管理中。 |
| 注册错误 | 重名、占用参数、元数据抛错、能力缺失、默认值越界均只影响当前注册。 |
| 配置 | 分别验证八种输入，包含上下限、小数、非法枚举、相对路径、重复目录及中文路径。取消对话框保留原值。 |
| 配置迁移 | 旧版本逐级转换，未来版本不被覆盖。恢复默认只修改所选平台。 |
| 错误处理 | 检查 FailureCodes 与本地化提示一致。确认 `<ptn>` 替换为声明名称，异常原文仅进入日志。 |
| 国际化 | 切换简体中文与英文。核对选项和枚举标签，确认配置键、选择值与平台名保持稳定。 |
| 缺失与异常 | 平台缺失、禁用、无权限、解析失败、第二个库离线时，已有游戏不进入删除候选；其他平台继续完成。 |
| 空库 | 仅权威清单完整且为空时允许根据稳定身份判断卸载。 |
| 去重 | 同一游戏使用不同启动地址或旧快捷方式时，分类与实际导入结果一致。同名不同 ID 可同时存在。 |
| 删除复核 | 扫描后恢复游戏或切换路径，清理前重新读取，身份改变、异常和未知都跳过。 |
| 启动 | 主启动、备用命令、自定义管理器、客户端本身及图标来源分别验证。 |
| 生命周期 | 取消等待、关闭窗口、超时后迟到的结果、重复检测、禁用再启用、切换存储模式不应产生旧回调或提前释放。 |

### 回归用例位置

- [PlatformContractFeatures.cs](../Test/Regression/PlatformContractFeatures.cs) 用独立的模拟插件检查元数据隔离、能力缺失、配置类型、迁移、取消和延迟释放。
- [RemainingFeatures.cs](../Test/Regression/RemainingFeatures.cs) 覆盖帮助发现、错误参数、混合扫描、身份识别与清单解析。
- [CoreGapFeatures.cs](../Test/Regression/CoreGapFeatures.cs) 覆盖本地条目、失效检查和批量清理。
- [WeGameFeatures.cs](../Test/Regression/WeGameFeatures.cs) 覆盖 WeGame 清单和目录匹配。

新增夹具应使用隔离游戏库，避免读写真实用户的安装清单或清理真实游戏。实机验收记录平台版本、系统版本、库数量、触发步骤和观测结果。
