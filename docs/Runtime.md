# 运行生命周期

## 普通启动

1. [Program](../Program.cs) 解析启动参数并应用调试路径。
2. 任务栏启动请求按条目 Id 读取游戏库并调用 LaunchService。
3. 普通启动先尝试唤醒快速启动宿主，再尝试取得单实例互斥量。
4. 已有窗口时发送激活请求并退出新进程。
5. 首个实例初始化 WinUI，加载配置并创建窗口。

## 快速启动

[ServiceHost](../Core/ServiceHost.cs) 使用独立互斥量和命名管道。WAKE 请求唤醒窗口，EXIT 请求结束宿主。[QuickStartService](../Core/QuickStartService.cs) 维护登录自启项和设置。注册失败时不应将设置显示为已启用。

宿主可预热配置、图标与界面。关闭窗口后的行为受快速启动和关闭设置影响。退出入口需要处理未完成的保存、待刷新任务栏及日志。

## 退出

[ExitSaveController](../Core/ExitSaveController.cs) 尝试保存。失败时由界面提供停留、重试或放弃选择。只有保存成功或用户选择放弃时才继续退出。

JumpListService.FlushPending 等待刷新队列，LogService.FlushAndStop 结束日志写入。等待存在期限，退出时应记录未完成情况。

## 调试

-debug 将配置隔离到当前工作目录，跳过正常任务栏注册。运行多个副本前确认单实例行为和工作目录。快速启动、窗口唤醒和实际安装行为需要结合非调试环境检查。
