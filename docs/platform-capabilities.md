# 平台能力声明

[索引](README.md) · [接口参考](platform-api.md) · [声明校验](../Core/PlatformOptions.cs)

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

## 组合规则

- PlatformPlugin 默认声明 Scan。一个只识别客户端的插件应显式返回 Manager，并实现 IsManager。
- ManifestPlatform 已提供 Scan、Validation、Libraries、Identity、Installation 五个标志。派生类需提供 Probe、DiscoverLibraries、ReadLibrary 和 Identity。添加管理器或图标解析时使用 `base.Capabilities | ...`。
- 覆盖 ReadForDeletionAsync 或 IsLocalTargetInstalled 需要 Validation。只支持发现、无法证明卸载的平台应保留 Unknown。
- Detect、DetectAsync、附加路径匹配和配置不要求额外标志。扫描参数只针对支持 Scan 的适配器生成。
- 未知标志、只实现半对可执行文件接口、实现与标志不一致均拒绝注册。平台名和参数不区分大小写。保留 User、公共扫描参数、帮助参数以及需要值的 CLI 参数。

## 排查顺序

先用 `platforms --list --json` 检查注册结果和能力，再用 `platforms --probe --json` 检查数据源。平台未出现时查看注册日志。已注册但没有扫描参数时检查 Scan 和 ScanAsync。
