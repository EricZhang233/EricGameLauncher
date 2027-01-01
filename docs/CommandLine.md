# CLI 集成与扩展

## 入口

[CLI 项目](../Components/main.cli/) 构建 EricGameLauncher.Cli.exe。实际命令处理位于 [CliService](../Core/CliService.cs)，参数解析位于 [CliArguments](../Core/CliArguments.cs)。CLI 与 GUI 共用 ConfigService、ItemService、LaunchService 和平台服务。

运行以下命令查看当前版本的帮助和集成指南。

```powershell
EricGameLauncher.Cli.exe help
EricGameLauncher.Cli.exe scan --help
EricGameLauncher.Cli.exe skill
```

内嵌指南位于 [CliSkill.embed.md](../Components/main.cli/CliSkill.embed.md)，随命令输出。发行目录的 SKILL.md 用于引导 Agent 加载完整指南。

## 命令分组

| 命令 | 用途 |
| --- | --- |
| list、search、platform | 查询条目或识别启动目标的平台 |
| add、edit、remove、restore | 修改活动库与回收站 |
| launch | 启动条目或指定路径 |
| recycle、sort | 回收站清理和库排序 |
| scan、platforms | 扫描游戏、检查和配置平台 |
| settings、storage、config | 设置、存储模式和配置归档 |
| update、announcements | 更新与公告 |
| install、uninstall、exit | 安装状态与应用退出 |
| help、skill、version | 帮助、集成指南和版本 |

支持 JSON 的命令使用 --json 输出机器可读结果。脚本应检查退出码并解析 JSON，不依赖本地化的终端文字。使用 Id 定位条目可以避免同名标题歧义。

## 扩展命令

1. 在 CliService 的 Commands 中登记名称、允许的选项和帮助资源键。
2. 在 CliArguments 中声明带值和布尔参数，补充互斥关系与必填校验。
3. 调用现有 Core 服务执行业务，避免在 CLI 中直接修改 YAML。
4. 在 text.yaml 的 CLI 分区维护帮助与错误文案，同步内嵌指南中相关契约。
5. 在 Test/Regression 增加参数错误、成功输出及失败退出码用例。

平台扫描参数来自平台注册信息。新增平台优先按 [GamePlatform](GamePlatform.md) 注册，检查帮助中是否自动出现。

## 调用示例

```powershell
EricGameLauncher.Cli.exe list --json
EricGameLauncher.Cli.exe search "steam" --json
EricGameLauncher.Cli.exe platforms --list --json
EricGameLauncher.Cli.exe platforms --probe --json
EricGameLauncher.Cli.exe scan --classify --json
```

查询库后从返回的条目中取 Id，传给 launch、edit 或 remove。标题可能重复。调用修改命令前先检查帮助，部分命令要求互斥的选择条件。

```powershell
EricGameLauncher.Cli.exe launch --help
EricGameLauncher.Cli.exe config --help
EricGameLauncher.Cli.exe recycle --help
```

## 结果处理

CLI 以 0 表示命令完成，非零表示命令失败。JSON 模式下仍应检查退出码。扫描可以部分完成，即使命令返回 0，也需检查 scanStatus。分类输出中 newGames、existingGames、unverifiedGames 和 invalidGames 分别表示新增、已存在、未验证和失效。invalidGames 仅在请求分类或失效检查时提供。

scan 的导入和失效清理会修改库。自动化应先读取分类结果，再根据用途明确选择写入操作。失效清理会重新验证候选项目。

## 参数变更检查

同一选项在不同命令中可能有不同含义，例如 launch 的 --alt 是开关，add 的 --alt 接受命令值。修改参数时同时核对 CliArguments.Parse 的命令分支和 Commands 中的允许列表。帮助文本来自 text.yaml，内嵌指南随 CLI 构建。

