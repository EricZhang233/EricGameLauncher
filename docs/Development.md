# 开发指南

## 环境与日常构建

使用 Windows 11、PowerShell 7、global.json 指定的 .NET SDK 和匹配的 Windows App Runtime。项目统一使用 x64 构建，ARM64 系统通过 Windows 的 x64 模拟运行。

在仓库根目录执行 Debug 构建

```powershell
dotnet build EricGameLauncher.csproj -c Debug
```

本地通常只构建 Debug。正式发行由 GitHub 工作流生成，版本来自 Version.cs。详见 [构建与发布](../.github/BUILDING.md)。

## 代码组织

- Core 保存业务模型和服务，桌面端与 CLI 共用。
- UI 保存 WinUI 控件及交互逻辑。业务规则应放在 Core，避免 CLI 与桌面端行为分歧。
- Components 包含 CLI、主更新器和配置版本更新器。
- installer 包含安装器资源与实现。
- Test 包含自动测试、集成夹具和覆盖说明。
- text.yaml 提供界面语言资源，Text 负责加载。CLI 文案通过独立资源分区读取。

## 界面改动

优先复用 UI 中已有的控件、资源和主题样式。新增可见文字同步维护中文与英文资源。长时间操作应支持取消，窗口关闭后避免继续更新控件。编辑面板使用草稿，保存通过业务服务处理。

自定义动画开始前读取 UISettings.AnimationsEnabled。系统禁用动画时直接设置目标状态并执行必要的清理。

## 功能扩展

| 改动 | 参考 |
| --- | --- |
| 新增平台 | [GamePlatform](GamePlatform.md) |
| 修改配置或条目 | [数据生命周期](DataLifecycle.md) |
| 修改 CLI | CliArguments 处理参数，CliService 维护命令、帮助及 JSON 输出，内嵌指南位于 Components/main.cli |
| 修改更新与打包 | [构建与发布](../.github/BUILDING.md) |
| 增加回归用例 | [测试说明](../Test/README.md)和[覆盖矩阵](../Test/COVERAGE.md) |

普通构建、运行和提交不自动执行测试。完整测试的唯一入口是仓库根目录的 dotnet test，按仓库约定在准备发布 Release 时运行，或在用户明确要求时运行。
