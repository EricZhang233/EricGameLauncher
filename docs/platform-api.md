# 平台接口参考

[索引](README.md) · [接入步骤](platform-development.md) · [能力表](platform-capabilities.md)

接口属于 EGL 内部源码。实现类放入 [Core/Platforms](../Core/Platforms/)，与主程序共同编译。下表对应 [PlatformPlugin](../Core/PlatformPlugin.cs) 和 [数据模型](../Core/PlatformModels.cs)。

## 声明和元数据

| 接口 | 输入、输出和约束 |
| --- | --- |
| RegisterPlatformAttribute<T>(order = 100) | 程序集声明。T 必须是有公共无参构造函数的具体适配器。序号越小越先匹配。 |
| PlatformPlugin(name, option, protocol = "", manager = null) | Name 是持久化平台名，Option 是配置和 CLI 标识。协议前缀按大小写不敏感匹配。manager 是已验证的默认启动地址。 |
| Capabilities | 返回 PlatformCapabilities 组合。注册时读取并检查，运行时使用 Contract.Flags 快照。 |
| Fields、SettingsVersion | 返回 PlatformField 列表和初始为 1 的整数版本。声明在注册时冻结，必须与用户配置无关。 |
| AcceptOption(field, value) | 输入固定 PlatformField 和已标准化的值。返回 false 拒绝该值；抛出异常也会阻止写入。 |
| Migrate(fromVersion, values) | 在字典副本中执行一次从 N 到 N+1 的变换。不得改写配置文件。 |
| Context | 读取当前平台设置。提供 Get、GetBoolean、GetInteger、GetNumber、GetFolders。未知键会抛出异常。 |
| Initialize、Shutdown、ClearCache | 均无参数。首次业务调用前初始化，停止时默认调用 ClearCache。详见[生命周期](platform-lifecycle.md)。 |

## 识别、启动和图标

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

## 扫描和验证

| 方法 | 约定 |
| --- | --- |
| Probe() | 返回 PlatformAvailability。Available 表示可访问数据源，Missing 表示缺失，Unknown 允许继续尝试。Failed 进入失败记录，Disabled 跳过。 |
| DiscoverLibraries() | 返回 IEnumerable<string>。探测列表按大小写不敏感去重。清单基类将对每个目录调用 ReadLibrary。 |
| ScanAsync(token) | 返回 `Task<PlatformRead>`。返回完整列表或 [PlatformError](platform-messages.md)，空列表表示成功且没有游戏。 |
| ManifestPlatform.ReadLibrary(directory, token) | 必须返回一个库的完整列表。目录不可读或解析不全时抛出异常。没有发现任何库时基类返回 NotInstalled。 |
| PrepareGames(games) | 底层校验非空 Title、ExePath，覆盖 PlatformBadge。ManagerPath 可选，ItemId 由底层关联已有条目时填写。 |
| Validate(path, games, includeLocal) | 返回 Valid、Invalid 或 Unknown。games 可能含其他平台，须按 PlatformBadge 筛选。includeLocal 表示本次是否包含本地项目。 |
| IsLocalTargetInstalled(path) | 返回 bool?。仅在能确认特殊本地目标时返回 true 或 false，未命中返回 null。 |
| ReadForDeletionAsync(token) | 默认重新扫描。返回标准错误或抛出异常会跳过该平台。可直接查询系统的适配器可改由 Validate 实时核验。 |

## 失败边界

注册失败只跳过当前声明。业务调用通过 [PlatformService](../Core/PlatformService.cs) 处理，识别不匹配返回 null，验证异常返回 Unknown，启动转换异常返回空命令并阻止该次启动。取消令牌触发时保留 OperationCanceledException。不要把权限不足、超时或清单损坏转换成空列表。
