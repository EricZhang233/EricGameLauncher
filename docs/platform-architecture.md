# 平台架构

[文档索引](README.md) · [接入指南](platform-development.md) · [配置与诊断](platform-settings.md)

## 代码位置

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

## 一次扫描

1. 程序从自身程序集读取注册声明，按序号和类型名排序。构造失败、重名或参数冲突的适配器会被跳过并记录日志。
2. 全量扫描请求全部声明 Scan 的已注册平台，并检查本地项目。指定平台时只核验请求范围内的条目。禁用或缺失的平台不读取游戏清单。
3. 每个平台独立探测和读取。完整的空清单表示扫描成功，平台缺失时返回 NotInstalled，数据损坏或库不完整时返回[标准错误](platform-messages.md)或抛出异常。多库清单必须全部读取成功才能提交结果。
4. 底层检查名称和启动路径，填写平台名，按游戏身份合并重复结果。分类和导入共享身份与附加匹配规则。
5. 项目状态分为有效、失效、未验证。未请求的平台不进入本次分类。缺失、禁用、超时或扫描失败的平台只能产生未验证项目。清理前重新读取相关库并核对条目身份与有效性。

## 生命周期与边界

适配器构造时只声明元数据，首次使用时初始化。设置变更、存储模式切换和进程退出会触发资源释放。已有调用尚未结束时延迟释放。再次使用时按需初始化。

同一插件的扫描、异步识别和探测串行执行。等待超时或取消时，调用方停止等待，迟到的结果不会覆盖扫描状态。进程内的同步系统调用可能继续执行，插件应在遍历和异步调用之间响应取消。同步身份、匹配和启动解析必须保持轻量。

插件随程序编译并共享进程权限。运行时不加载外部 DLL。
