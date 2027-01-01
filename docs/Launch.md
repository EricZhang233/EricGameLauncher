# 启动与任务栏

## 启动路径

[LaunchService](../Core/LaunchService.cs) 从 AppItem 选择目标。使用代替启动时，优先取 AlternativeLaunchCommand。普通启动使用 ExePath，并在平台支持 CustomLaunch 时调用插件转换。管理器通过 LaunchManager 读取管理器路径，伴随命令由 RunAlongside 或调用方显式请求控制。

| 入口 | 行为 |
| --- | --- |
| Launch / LaunchAsync | 执行选定的游戏目标，成功后更新启动次数 |
| LaunchManager / LaunchManagerAsync | 单独启动管理器 |
| LaunchCustomCommandAsync | 执行自定义菜单命令 |
| ProcessRunner.Run | 解析目标并交给 Windows 启动 |

异步入口把进程启动工作移出界面线程。启动成功仅表示 Windows 接受了请求，不能据此确认游戏已经进入主菜单。伴随命令失败时，主程序可能已经启动，调用方应显示返回的错误。

## 目标解析

[ProcessRunner](../Core/ProcessRunner.cs) 展开环境变量。普通文件通过 SplitPath 分离路径和参数，包含空格的路径应使用双引号。协议地址交由系统处理，Windows 应用标识使用专门的启动分支。管理员标志按对应动作传入。

GetLaunchTarget、GetManagerTarget 和 GetAlongsideTarget 只解析目标。新增启动方式时应同时检查 GUI、CLI 和任务栏入口是否使用同一服务。

## 快速启动与单实例

[Program](../Program.cs) 优先尝试唤醒快速启动宿主。普通启动通过 SingleInstance 取得互斥量，后续实例通知已有窗口激活后退出。ServiceHost 使用独立的宿主互斥量和命名管道处理 WAKE、EXIT。

QuickStartService 维护登录自启设置。修改快速启动逻辑时检查启用、停用、已有宿主、唤醒失败和正常退出路径。调试模式使用独立配置，避免影响日常设置。

## 任务栏列表

[JumpListService](../Core/JumpListService.cs) 监听配置变更并排队刷新。已固定的平台项目单独分组，其他项目按固定状态和启动次数组织。列表任务调用主程序的 --jump-launch 并传入条目 Id，入口重新读取活动库后启动。

刷新使用 STA 队列和 NativeJumpList 发布。图标可能转换为缓存 ICO，发布前后维护引用。退出时等待待处理刷新完成。调试模式跳过任务栏注册和刷新。

## 刷新队列

[StaRefreshQueue](../Core/StaRefreshQueue.cs) 合并连续的刷新请求。工作线程以 STA 执行任务栏发布，刷新期间的新请求会触发下一轮处理。Idle 表示当前队列已空。刷新失败会记录日志，下一次请求可以重试。

任务栏项目启动时重新读取库，因此已移除的条目不会继续执行。修改分组或排序时检查固定平台、固定游戏和普通游戏的顺序。

