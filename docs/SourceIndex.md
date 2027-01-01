# 源码与文档索引

本页用于定位实现和检查文档覆盖。表中列出模块的主要源码入口，详细行为见对应章节。新增或移动模块时同步更新索引。

## Core

| 源码 | 说明 |
| --- | --- |
| Item、ItemQuery、ItemService | [游戏库与扫描](GameLibrary.md) |
| ScanService、PlatformScan | [游戏库与扫描](GameLibrary.md)、[平台适配](GamePlatform.md) |
| PlatformPlugin、PlatformModels、PlatformOptions、PlatformMessages、PlatformRegistry | [平台适配](GamePlatform.md)的契约与声明章节 |
| PlatformContext、PlatformService、PlatformGameCore、PlatformRecognition | [平台适配](GamePlatform.md)的生命周期与识别章节 |
| Platforms 下各平台实现 | [平台适配](GamePlatform.md)的单文件接入与示例章节 |
| LaunchService、ProcessRunner | [启动与任务栏](Launch.md) |
| JumpListService、NativeJumpList、StaRefreshQueue | [启动与任务栏](Launch.md) |
| Config、Persistence、TimestampYaml | [数据生命周期](DataLifecycle.md) |
| ConfigurationArchive、ConfigurationTransfer | [数据生命周期](DataLifecycle.md) |
| LegacyProgramImport、WindowsFolders | [旧配置导入](LegacyImport.md) |
| StoragePolicy、StorageMigration、MigrationService、AppPaths | [数据生命周期](DataLifecycle.md) |
| PropertyDraftSession、PropertySaveController、ExitSaveController | [桌面交互](Desktop.md)、[运行生命周期](Runtime.md) |
| AppIconService、IconCacheMaintenance | [图标与缓存](Icons.md) |
| Converters | [界面资源](UiLayout.md) |
| Text、Foundation | [本地化](SettingsAndText.md)、[界面资源](UiLayout.md) |
| Announcement、ServerConfigManager | [公告与历史](Announcements.md) |
| CliArguments、CliService | [CLI](CommandLine.md) |
| StartupArgs、SingleInstance、ServiceHost、QuickStartService | [运行生命周期](Runtime.md) |
| AppInstallService、InstallRegistration、InstallShortcutService | [安装部署](Deployment.md) |
| Updater、UpdateDownload、UpdatePackageIntegrity | [更新组件](Updates.md) |
| LogService、SensitiveText | [故障定位](Diagnostics.md) |
| WinShell | [启动与任务栏](Launch.md)、[安装部署](Deployment.md) |

## 桌面与组件

| 源码 | 说明 |
| --- | --- |
| Program、App、MainWindow、MainView | [应用架构](Architecture.md)、[运行生命周期](Runtime.md)、[桌面交互](Desktop.md) |
| MainView.Platforms、ScannerDialogControl | [平台适配](GamePlatform.md)、[游戏库与扫描](GameLibrary.md) |
| PropertyPanelControl、RecycleBinFlyoutControl | [桌面交互](Desktop.md)、[游戏库与扫描](GameLibrary.md) |
| SearchFlyoutControl、SettingsFlyoutControl、IconSizeFlyoutControl | [桌面交互](Desktop.md)、[设置](SettingsAndText.md) |
| LauncherAdaptiveGridView、LauncherGridViewItem、EmbeddedXamlResources | [布局与资源](UiLayout.md) |
| AnnouncementFlyoutControl、UpdateHistoryOverlayControl、HtmlViewBuilder | [公告与历史](Announcements.md) |
| NotificationCenterControl、EmptyStateControl | [桌面交互](Desktop.md) |
| Components/main.cli | [CLI](CommandLine.md) |
| Components/updater.main | [更新组件](Updates.md) |
| Components/updater.cfgver | [更新组件](Updates.md)、[数据生命周期](DataLifecycle.md) |
| installer | [安装部署](Deployment.md) |

## 构建与验证

| 文件或目录 | 说明 |
| --- | --- |
| Version.cs、Directory.Build.props、Directory.Build.targets、EricGameLauncher.csproj、global.json | [构建与发布](../.github/BUILDING.md) |
| text.yaml | [设置与本地化](SettingsAndText.md) |
| .github/scripts、.github/workflows | [构建与发布](../.github/BUILDING.md) |
| Test/Core、Test/Regression | [测试说明](../Test/README.md)、[覆盖矩阵](../Test/COVERAGE.md) |
| Test/LaunchFixture、Test/LogStress、Test/UpdateIntegrity | [测试说明](../Test/README.md)、[覆盖矩阵](../Test/COVERAGE.md) |
| Test/UiHarness、Test/Support、Test/Scripts、Test/Test.targets | [测试说明](../Test/README.md) |
| Test/Directory.Build.props、Test/Directory.Build.targets | [测试说明](../Test/README.md) |
| agents.md | [仓库开发规范](../agents.md) |

## 更新文档的时机

- 修改公共接口时更新调用方、状态说明和失败处理。
- 新增配置字段时更新默认值、存储、迁移和 CLI 说明。
- 修改界面时更新交互流程及异步取消说明。
- 修改构建或测试入口时同步对应的构建文档与测试说明。

## 细分入口

| 文件 | 用途与文档 |
| --- | --- |
| SqliteLibraryReader | 平台清单读取辅助，见 [平台适配](GamePlatform.md) |
| SteamPlatform、EpicPlatform、GooglePlayPlatform、WeGamePlatform、XboxPlatform | 各平台识别、扫描与验证，见 [平台适配](GamePlatform.md) |
| MigrationRules、StartupStorageMigration、StorageDocuments、StoragePaths | 历史目录与启动迁移，见 [数据生命周期](DataLifecycle.md) |
| UpdateTransaction | 更新文件操作，见 [更新组件](Updates.md) |
| MainView.xaml、PropertyPanelControl.xaml、ScannerDialogControl.xaml | 主界面、编辑和扫描布局，见 [桌面交互](Desktop.md) |
| SearchFlyoutControl.xaml、SettingsFlyoutControl.xaml、IconSizeFlyoutControl.xaml | 搜索与设置布局，见 [桌面交互](Desktop.md) |
| RecycleBinFlyoutControl.xaml、NotificationCenterControl.xaml、EmptyStateControl.xaml | 回收站、通知与空状态，见 [桌面交互](Desktop.md) |
| AnnouncementFlyoutControl.xaml、UpdateHistoryOverlayControl.xaml | 公告和历史展示，见 [公告与历史](Announcements.md) |

