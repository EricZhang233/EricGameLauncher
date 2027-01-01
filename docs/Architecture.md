# 应用架构

## 入口与进程

- [Program.cs](../Program.cs) 启动 WinUI，处理任务栏启动请求、单实例和快速启动唤醒。
- [MainWindow](../MainWindow.xaml.cs) 管理窗口与退出，[MainView](../UI/MainView.xaml.cs) 组织桌面交互。
- [CLI](../Components/main.cli/) 使用 [CliService](../Core/CliService.cs) 解析命令，调用与桌面端共用的 Core 服务。命令清单由 CLI 帮助和内嵌 skill 提供。
- [ServiceHost](../Core/ServiceHost.cs) 支持快速启动宿主，通过命名管道接收唤醒和退出请求。

## Core 服务

| 模块 | 职责 |
| --- | --- |
| Item、ItemService、ItemQuery | 游戏条目、增删改、排序、搜索及回收站 |
| LaunchService、ProcessRunner | 解析启动目标并执行主程序、管理器或伴随命令 |
| PlatformService、PlatformScan、ScanService | 平台调用、扫描调度与条目分类 |
| ConfigService、ConfigPersistence | 设置与游戏库读写、数据变更通知 |
| ConfigurationArchive、StorageMigration | 配置导入导出与存储模式迁移 |
| JumpListService、NativeJumpList | 任务栏跳转列表维护 |
| UpdateService、更新器组件 | 检查版本、下载并交给独立更新器处理 |
| Text、LogService | 内嵌语言资源和日志 |

游戏平台的契约与接入说明见 [GamePlatform](GamePlatform.md)。

## 数据流

桌面端通过服务执行修改，持久化成功后由数据变更通知同步界面。CLI 通过相同的服务读取和修改配置。涉及共享文件的修改应使用 ConfigService 提供的入口，避免绕过并发协调和数据校验。

条目编辑使用草稿，保存时比较原始内容与当前数据以处理冲突。图标提取产生的临时资源由草稿会话跟踪，放弃编辑时清理。任务栏列表在相关条目变化后刷新。

## 启动与更新

普通启动先检查快速启动宿主和单实例，再初始化界面。启动目标可由平台转换，执行结果成功后更新启动次数。启动管理器和自定义命令使用各自的服务入口。

更新检查和历史记录由 UpdateService 获取。主程序调用独立更新器完成应用文件更新，配置版本迁移由 updater.cfgver 负责。发布流程见 [构建与发布](../.github/BUILDING.md)。

## 进程边界与调用方向

桌面进程和 CLI 是独立进程。两者共享源代码和数据格式，通过磁盘持久化与命名互斥量协调写入。不要依赖桌面进程内的静态变量向 CLI 传递状态。

```text
桌面控件 ──> Core 业务服务 ──> ConfigService ──> YAML / 图标
CLI 参数 ──> CliService ──> Core 业务服务
扫描请求 ──> PlatformScan ──> PlatformService ──> 平台插件
更新请求 ──> UpdateService ──> updater.main
配置升级 ──> MigrationService ──> updater.cfgver
```

平台插件提供平台专用数据和操作。调度、超时、错误映射和公共配置位于 Core。桌面控件负责显示和交互，CLI 负责参数及输出格式。新增业务规则时优先放入两种入口共用的服务。

## 状态传播

| 状态 | 所有者 | 更新方式 |
| --- | --- | --- |
| 游戏库持久数据 | ConfigService | MutateItems 在锁内读取最新文件并写回 |
| 编辑中的内容 | PropertyPanelControl、草稿会话 | 保存时与最新条目合并 |
| 扫描结果 | 当前扫描会话 | 平台完成后分类，窗口关闭时取消 |
| 任务栏任务 | JumpListService | 配置变更后排队重建 |
| 当前语言 | Text | 根据设置加载内嵌语言资源 |

DataChanged 是进程内通知。跨进程操作可能改变磁盘数据，因此执行写入前应重新读取，界面需要按操作结果重新同步。

## 修改入口选择

新增条目规则先检查 ItemService 与配置 DTO。新增启动目标先检查 LaunchService 和 ProcessRunner。新增平台能力按 GamePlatform 的契约接入。修改窗口行为先检查 MainView 与对应控件的生命周期。每项变更都应检查 CLI 是否需要同步支持。

