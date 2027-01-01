# 平台配置与诊断

[文档索引](README.md) · [平台架构](platform-architecture.md)

在「扫描本地游戏」窗口点击右上角的齿轮打开「游戏平台」。保存后按新配置重新扫描，取消则保留原有结果和勾选项。「检测平台」按已保存的配置查询扫描数据源状态和库目录。

| 选项 | 默认值 | 行为 |
| --- | --- | --- |
| enabled | true | 关闭后跳过该适配器的扫描和识别。已有条目保留，可继续使用保存的启动路径。 |
| timeout | 120 | 每个平台独立计时，支持 1 到 3600 秒的整数。 |

配置由 EGL 保存在当前存储模式的 settings.yaml 中。平台的 CLI 选项名作为配置键。专属选项仅用于非敏感配置。

「恢复默认」会重置当前平台的启用开关、超时和全部专属设置。点击保存后生效。若配置版本过高或迁移失败，该平台会停止工作并保留原配置。建议先备份配置，确认无需保留旧值后再重置。

## CLI

```powershell
EricGameLauncher.Cli.exe platforms --list --json
EricGameLauncher.Cli.exe platforms --probe --json
EricGameLauncher.Cli.exe platforms --set steam.timeout=180
EricGameLauncher.Cli.exe platforms --set wegame.enabled=false
EricGameLauncher.Cli.exe scan --classify --json
```

使用 `platforms --list --json` 查看 Schema 中的选项类型、默认值、范围和枚举值。使用小数点表示小数，多个目录以分号分隔并将整个赋值参数放在引号中。使用 `platforms --reset google` 立即恢复 Google Play Games 的默认设置。详细约定见[配置开发](platform-configuration.md)。

平台检测只检查数据源和库位置。完整扫描还会解析游戏条目。检测可用而扫描失败时，请检查清单内容、目录权限、离线磁盘和超时设置。Xbox 检测使用 Windows 程序包服务。扫描结果中的 scanStatus 给出已完成、不可用及失败的平台，FailureCodes 提供[稳定错误码](platform-messages.md)，Failures 提供当前语言的提示，unverifiedGames 列出不能确认的已有项目。
